/* Interactive BizLink terminal. All SIPE and model work stays on the main thread. GPLv2+. */
#include "signin.h"
#include <locale.h>
#include <stdio.h>
#include <string.h>
#ifdef G_OS_WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#include <glib-unix.h>
#endif

typedef struct {
	char *uri, *name, *draft;
	GHashTable *groups;
	GQueue history;
	guint unread;
	gint64 status;
} Peer;

typedef struct {
	GHashTable *peers;
	Peer *chat, *pending;
	sfb_client *client;
	char *allowed, *pending_text;
	gboolean used;
	char *self;
	gint64 status;
	gboolean demo, connected, quit, interactive, ready;
	int result;
} App;

static void peer_free(gpointer data)
{
	Peer *p = data;
	g_hash_table_destroy(p->groups);
	g_queue_clear_full(&p->history, g_free);
	g_free(p->draft);
	g_free(p->name);
	g_free(p->uri);
	g_free(p);
}

/* Never interpret remote names or message contents as terminal commands. */
static char *clean(const char *text)
{
	char *str = g_utf8_make_valid(text ? text : "", -1);
	GString *out = g_string_new(NULL);
	for (char *p = str; *p; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);
		g_string_append_unichar(out, g_unichar_iscntrl(c) ? ' ' : c);
	}
	g_free(str);
	return g_string_free(out, FALSE);
}

static Peer *peer(App *app, const char *address, gboolean create)
{
	if (!address || !*address) return NULL;
	if (!g_ascii_strncasecmp(address, "sip:", 4)) address += 4;
	g_autofree char *text = clean(address);
	g_autofree char *key = g_ascii_strdown(text, -1);
	Peer *p = g_hash_table_lookup(app->peers, key);
	if (!p && create) {
		p = g_new0(Peer, 1);
		p->uri = g_steal_pointer(&key);
		p->groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		g_hash_table_insert(app->peers, p->uri, p);
	}
	return p;
}

static void prompt(App *app)
{
	if (app->interactive && app->ready && !app->quit)
		g_print("%s> ", app->chat ? app->chat->uri : "bizlink");
}

static void record(App *app, Peer *p, const char *text, gboolean outgoing)
{
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *clock = g_date_time_format(now, "%H:%M:%S");
	g_autofree char *body = clean(text);
	char *line = g_strdup_printf("[%s] %s  %s", clock, outgoing ? "Вы" : p->uri, body);
	g_queue_push_tail(&p->history, line);
	if (p->history.length > 200) g_free(g_queue_pop_head(&p->history));
	if (!outgoing && app->chat != p) p->unread++;
	g_print("%s\n", line);
}

static void event(void *data, const sfb_event *e)
{
	App *app = data;
	Peer *p;
	switch (e->kind) {
	case SFB_EV_CONNECTED:
		app->connected = TRUE;
		g_free(app->self);
		app->self = clean(e->a);
		g_print("Вход выполнен · %s\n", app->self);
		break;
	case SFB_EV_CONNECTION_ERROR: {
		g_autofree char *error = clean(e->a);
		g_printerr("Ошибка подключения · %s\n", error);
		app->connected = FALSE;
		app->result = 3;
		app->quit = TRUE;
		break;
	}
	case SFB_EV_SELF_STATUS:
		app->status = e->n1;
		break;
	case SFB_EV_BUDDY:
		p = peer(app, e->a, e->n1 != 0);
		if (!p) break;
		if (e->n1) {
			g_hash_table_add(p->groups, clean(e->c));
			if (e->b && *e->b) {
				g_free(p->name);
				p->name = clean(e->b);
			}
		} else {
			g_autofree char *group = clean(e->c);
			g_hash_table_remove(p->groups, group);
		}
		break;
	case SFB_EV_BUDDY_LIST_END:
		g_print("\nСписок контактов обновлён. Открыть список — /contacts\n");
		prompt(app);
		break;
	case SFB_EV_BUDDY_STATUS:
		p = peer(app, e->a, TRUE);
		if (!p) break;
		if (p == app->chat && p->status != e->n1) {
			g_print("\n%s · %s\n", p->uri, activity(e->n1));
			prompt(app);
		}
		p->status = e->n1;
		break;
	case SFB_EV_IM_ACCEPTED:
		p = peer(app, e->a, FALSE);
		if (p && p == app->pending) {
			g_print("\nSIP %d (%s) · сообщение принято для %s\n", (int)e->n1, e->b, p->uri);
			record(app, p, app->pending_text, TRUE);
			app->pending = NULL;
			g_clear_pointer(&app->pending_text, g_free);
			prompt(app);
		}
		break;
	case SFB_EV_IM_UNCONFIRMED:
		p = peer(app, e->a, FALSE);
		if (p && p == app->pending) {
			g_printerr("\nСервер не подтвердил отправку. Сообщение могло дойти, повторно оно не отправлено.\n");
			app->pending = NULL;
			g_clear_pointer(&app->pending_text, g_free);
			app->result = 5;
			prompt(app);
		}
		break;
	case SFB_EV_MESSAGE_ERROR:
	case SFB_EV_NOTIFY_ERROR: {
		g_autofree char *reason = clean(e->b);
		g_printerr("\nОшибка BizLink · %s\n", reason);
		if (app->pending && e->kind == SFB_EV_MESSAGE_ERROR) {
			app->pending = NULL;
			app->result = 5;
		}
		prompt(app);
		break;
	}
	case SFB_EV_IM:
		p = peer(app, e->a, TRUE);
		if (!p) break;
		if (app->interactive) g_print("\n");
		record(app, p, e->b, FALSE);
		prompt(app);
		break;
	default:
		break;
	}
}

static void demo_start(App *app)
{
	event(app, &(sfb_event){.kind=SFB_EV_CONNECTED, .a="me@example.org"});
	app->status = 1;
	const char *names[] = {"Анна Волкова", "Иван Орлов", "Лена Ким"};
	const char *ids[] = {"anna@example.org", "ivan@example.org", "lena@example.org"};
	int states[] = {1, 4, 8};
	for (guint i = 0; i < G_N_ELEMENTS(ids); i++) {
		event(app, &(sfb_event){.kind=SFB_EV_BUDDY, .a=ids[i], .b=names[i], .n1=1});
		event(app, &(sfb_event){.kind=SFB_EV_BUDDY_STATUS, .a=ids[i], .n1=states[i]});
	}
	event(app, &(sfb_event){.kind=SFB_EV_IM, .a=ids[0], .b="Привет! Это локальный чат."});
}

static void describe(Peer *p)
{
	g_print("%-14s  %s  %s", activity(p->status), p->uri, p->name ? p->name : "");
	if (p->unread) g_print("  [%u новых]", p->unread);
	if (p->draft) g_print("  [черновик]");
	g_print("\n");
}

static void listing(App *app, gboolean chats, const char *filter)
{
	g_autoptr(GList) keys = g_list_sort(g_hash_table_get_keys(app->peers), (GCompareFunc)g_strcmp0);
	g_autofree char *needle = g_utf8_casefold(filter, -1);
	guint count = 0;
	for (GList *it = keys; it; it = it->next) {
		Peer *p = g_hash_table_lookup(app->peers, it->data);
		if (chats ? (!p->history.length && !p->draft) : !g_hash_table_size(p->groups)) continue;
		g_autofree char *name = g_utf8_casefold(p->name ? p->name : "", -1);
		if (!strstr(name, needle) && !strstr(p->uri, needle)) continue;
		describe(p);
		count++;
	}
	g_print("Всего найдено — %u\n", count);
}

static void history(Peer *p)
{
	if (!p->history.length) g_print("История текущего сеанса пуста.\n");
	for (GList *it = p->history.head; it; it = it->next)
		g_print("%s\n", (char *)it->data);
	if (p->draft) g_print("Черновик · %s\n", p->draft);
	p->unread = 0;
}

static void compose(App *app, Peer *p, const char *body)
{
	if (!p) {
		g_print("Откройте чат командой /chat адрес.\n");
		return;
	}
	if (!*body) {
		g_print("Укажите текст сообщения.\n");
		return;
	}
	if (!app->demo) {
		g_free(p->draft);
		p->draft = clean(body);
		g_print("Отправка отключена. Черновик для %s сохранён до выхода.\n", p->uri);
		return;
	}
	/* This path is entirely offline. No SIPE handle is available to commands. */
	record(app, p, body, TRUE);
	g_autofree char *reply = g_strconcat("Эхо · ", body, NULL);
	record(app, p, reply, FALSE);
}

static void send_once(App *app, Peer *p, const char *body)
{
	if (app->used || !g_str_equal(app->allowed, p->uri) || (!g_hash_table_size(p->groups) && !p->history.length)) {
		g_print("Отправка запрещена для этого адреса или уже использована.\n");
		return;
	}
	if (!*body) {
		g_print("Укажите текст сообщения.\n");
		return;
	}
	/* Consume permission before entering SIPE, including on failure or timeout. */
	app->used = TRUE;
	app->pending = p;
	app->pending_text = g_strdup(body);
	g_print("Ожидаю ответ SIP для %s…\n", p->uri);
	sfb_im_send(app->client, p->uri, body, 1, false);
}

static void help(void)
{
	g_print("/contacts [поиск]   контакты по имени или адресу\n"
	        "/status [адрес]     мой статус или статус контакта\n"
	        "/chats              переписки и черновики\n"
	        "/chat адрес         открыть чат по SIP-адресу\n"
	        "/history [адрес]    последние 200 сообщений за сеанс\n"
	        "/send адрес текст   отправка с --send-once, иначе черновик или демо\n"
	        "/draft              показать черновик открытого чата\n"
	        "/discard            удалить черновик открытого чата\n"
	        "/back               закрыть чат\n"
	        "/help               список команд\n"
	        "/quit               выйти\n"
	        "В открытом чате можно вводить текст без команды.\n");
}

static char *word(char **input)
{
	char *start = *input;
	*input += strcspn(start, " \t");
	if (**input) *(*input)++ = 0;
	return g_strstrip(start);
}

static void command(App *app, char *line)
{
	g_strstrip(line);
	if (!*line) return;
	if (*line != '/') {
		compose(app, app->chat, line);
		return;
	}
	char *cmd = word(&line);
	char *arg = g_strstrip(line);
	if (g_str_equal(cmd, "/quit")) app->quit = TRUE;
	else if (g_str_equal(cmd, "/help")) help();
	else if (g_str_equal(cmd, "/back")) app->chat = NULL;
	else if (g_str_equal(cmd, "/contacts") || g_str_equal(cmd, "/chats"))
		listing(app, g_str_equal(cmd, "/chats"), arg);
	else if (g_str_equal(cmd, "/status") && !*arg)
		g_print("%s · %s\n", app->self, activity(app->status));
	else if (g_str_equal(cmd, "/draft") || g_str_equal(cmd, "/discard")) {
		if (!app->chat) g_print("Сначала откройте чат.\n");
		else if (g_str_equal(cmd, "/discard")) {
			g_clear_pointer(&app->chat->draft, g_free);
			g_print("Черновик удалён.\n");
		} else g_print("%s\n", app->chat->draft ? app->chat->draft : "Нет черновика.");
	} else if (g_str_equal(cmd, "/chat") || g_str_equal(cmd, "/history") ||
	           g_str_equal(cmd, "/status") || g_str_equal(cmd, "/send")) {
		gboolean send = g_str_equal(cmd, "/send");
		char *address = send ? word(&arg) : arg;
		Peer *p = !*address && g_str_equal(cmd, "/history") ? app->chat : peer(app, address, FALSE);
		if (!p) g_print("Контакт не найден. Проверьте /contacts или /chats.\n");
		else if (send && app->allowed) send_once(app, p, g_strstrip(arg));
		else if (send) compose(app, p, g_strstrip(arg));
		else if (g_str_equal(cmd, "/status")) describe(p);
		else {
			if (g_str_equal(cmd, "/chat")) {
				app->chat = p;
				describe(p);
			}
			history(p);
		}
	} else g_print("Неизвестная команда. Справка — /help.\n");
}

/* A blocking terminal read must not stop GLib socket callbacks. The reader
 * owns only a queue reference, never a pointer to the session or client. */
static gpointer read_lines(gpointer data)
{
	GAsyncQueue *queue = data;
	char buf[8192];
	while (fgets(buf, sizeof buf, stdin)) {
		if (!strchr(buf, '\n') && !feof(stdin)) {
			int ch;
			do ch = getchar(); while (ch != '\n' && ch != EOF);
			g_printerr("Строка слишком длинная, пропущена.\n");
			continue;
		}
		g_async_queue_push(queue, g_utf8_make_valid(buf, -1));
		g_main_context_wakeup(NULL);
		if (g_str_equal(g_strstrip(buf), "/quit")) break;
	}
	g_async_queue_push(queue, g_strdup("/quit"));
	g_main_context_wakeup(NULL);
	g_async_queue_unref(queue);
	return NULL;
}

static gboolean timed_out(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

#ifndef G_OS_WIN32
static gboolean interrupt(gpointer data)
{
	((App *)data)->quit = TRUE;
	return G_SOURCE_CONTINUE;
}
#endif

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");
	App app = {0};
#ifdef G_OS_WIN32
	app.interactive = _isatty(_fileno(stdin));
	if (app.interactive) {
		SetConsoleCP(CP_UTF8);
		SetConsoleOutputCP(CP_UTF8);
	}
#else
	app.interactive = isatty(STDIN_FILENO);
#endif
	setvbuf(stdout, NULL, _IONBF, 0);
	gboolean from_stdin = FALSE, kerberos = FALSE;
	g_autofree char *recipient = NULL;
	GOptionEntry options[] = {
		{"send-once", 0, 0, G_OPTION_ARG_STRING, &recipient, "Одна команда /send указанному контакту", "SIP"},
		{"demo", 0, 0, G_OPTION_ARG_NONE, &app.demo, "Локальная демонстрация без сети", NULL},
		{"password-stdin", 0, 0, G_OPTION_ARG_NONE, &from_stdin, "Пароль в первой строке канала ввода", NULL},
		{"kerberos", 0, 0, G_OPTION_ARG_NONE, &kerberos, "Вход по билету Kerberos из системы, без пароля", NULL},
		{NULL}
	};
	g_autoptr(GOptionContext) args = g_option_context_new("--demo | signin server port [tls|tcp]");
	g_option_context_add_main_entries(args, options, NULL);
	if (!g_option_context_parse(args, &argc, &argv, NULL) ||
	    (app.demo && (argc != 1 || from_stdin || recipient)) || (!app.demo && argc < 4) ||
	    (app.interactive && from_stdin)) {
		g_printerr("sfb-cli --demo  |  sfb-cli signin server port [tls]  |  sfb-cli --help\n");
		return 2;
	}
	g_autofree char *allowed = NULL;
	if (recipient) {
		const char *addr = g_ascii_strncasecmp(recipient, "sip:", 4) ? recipient : recipient + 4;
		if (!g_regex_match_simple("^[A-Za-z0-9._+-]+@[A-Za-z0-9.-]+$", addr, 0, 0)) return 2;
		app.allowed = allowed = g_ascii_strdown(addr, -1);
	}
	g_autoptr(GHashTable) peers = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, peer_free);
	app.peers = peers;
	sfb_client *client = NULL;
	if (!app.demo) {
		int result = sign_in_client(argv, argc, from_stdin, kerberos, event, &app, &client);
		if (result) return result;
	}
#ifndef G_OS_WIN32
	guint signal_id = g_unix_signal_add(SIGINT, interrupt, &app);
#endif
	if (app.demo) {
		g_print("BizLink · Демо без сети. Ответы имитируются локально.\n");
		demo_start(&app);
	} else {
		app.client = client;
		if (app.allowed)
			g_print("BizLink · /send разрешена один раз для %s. Обычный текст остаётся черновиком.\n", app.allowed);
		else g_print("BizLink · Отправка отключена. Текст остаётся в черновиках.\n");
		gboolean expired = FALSE;
		guint timer = g_timeout_add(20000, timed_out, &expired);
		sfb_client_connect(client);
		while (!app.connected && !app.quit && !expired) g_main_context_iteration(NULL, TRUE);
		if (!expired) g_source_remove(timer);
		else {
			g_printerr("Истекло время подключения.\n");
			app.result = 4;
			app.quit = TRUE;
		}
	}
	if (!app.quit) {
		app.ready = TRUE;
		g_print("Команды — /help · Контакты — /contacts · Выход — /quit\n");
		prompt(&app);
		GAsyncQueue *lines = g_async_queue_new_full(g_free);
		g_thread_unref(g_thread_new("stdin", read_lines, g_async_queue_ref(lines)));
		while (!app.quit) {
			g_autofree char *line = g_async_queue_try_pop(lines);
			if (line) {
				command(&app, line);
				prompt(&app);
			}
			g_main_context_iteration(NULL, !line);
		}
		app.ready = FALSE;
		g_async_queue_unref(lines);
	}
	if (app.pending && app.connected) {
		gboolean expired = FALSE;
		guint timer = g_timeout_add(10000, timed_out, &expired);
		while (app.pending && app.connected && !expired) g_main_context_iteration(NULL, TRUE);
		if (!expired) g_source_remove(timer);
	}
	if (app.pending) {
		g_printerr("Подтверждение SIP не получено. Повторной отправки нет.\n");
		if (!app.result) app.result = 5;
	}
	g_free(app.pending_text);
	app.pending = NULL;
	if (client && app.connected) {
		sfb_client_deregister(client);
		gboolean done = FALSE;
		guint timer = g_timeout_add(500, timed_out, &done);
		while (!done && app.connected) g_main_context_iteration(NULL, TRUE);
		if (!done) g_source_remove(timer);
	}
#ifndef G_OS_WIN32
	g_source_remove(signal_id);
#endif
	if (client) sfb_client_free(client);
	g_free(app.self);
	return app.result;
}
