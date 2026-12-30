/* BizLink sign-in and presence monitor. GPLv2+. */
#include "signin.h"

typedef struct {
	int status;
	gboolean summary;
	GHashTable *contacts, *presence;
	guint messages, lists;
	sfb_client *client;
	const gchar *obey;	/* tests: the person whose messages are commands */
	GPtrArray *said;	/* texts sent, the number of a message is its place + 1 */
} Session;

/* Quote untrusted text, including terminal escape sequences. */
static void display(const char *kind, const char *who, const char *value)
{
	gchar *a = g_strescape(who ? who : "", NULL);
	gchar *b = g_utf8_make_valid(value ? value : "", -1);
	for (char *p = b; *p; ++p)
		if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
	g_print("%s %s %s\n", kind, a, b);
	g_free(a);
	g_free(b);
}

extern guint sfb_im_answer_seconds;

/* For the tests, by the server's order: "say one two" sends two messages, "shout one" an important one, "type" a typing notice. */
static void obey(Session *s, const char *order)
{
	gchar **words = g_strsplit(order, " ", 0);
	/* "access who 300 who -1": privacy levels, all at once */
	if (!g_strcmp0(words[0], "access")) {
		for (guint i = 1; words[i] && words[i + 1]; i += 2) sfb_access_set(s->client, words[i], atoi(words[i + 1]));
		g_strfreev(words);
		return;
	}
	if (!g_strcmp0(words[0], "here")) sfb_set_present(s->client, true);
	if (!g_strcmp0(words[0], "gone")) sfb_set_present(s->client, false);
	if (!g_strcmp0(words[0], "type")) sfb_typing(s->client, s->obey, true);
	for (guint i = 1; words[0] && words[i]; i++) {
		g_ptr_array_add(s->said, g_strdup(words[i]));
		sfb_im_send(s->client, s->obey, words[i], s->said->len, !g_strcmp0(words[0], "shout"));
	}
	g_strfreev(words);
}

static void fate(Session *s, const char *kind, const sfb_event *ev)
{
	display(kind, ev->a, ev->n2 > 0 && ev->n2 <= s->said->len ? g_ptr_array_index(s->said, ev->n2 - 1) : "?");
}

static void event(void *ctx, const sfb_event *ev)
{
	Session *s = ctx;
	switch (ev->kind) {
	case SFB_EV_CONNECTED:
		s->status = 0;
		if (s->summary) g_print("CONNECTED\n");
		else display("CONNECTED", ev->a, NULL);
		break;
	case SFB_EV_CONNECTION_ERROR:
		s->status = 3;
		display("ERROR", NULL, ev->a);
		break;
	case SFB_EV_BUDDY:
		if (!ev->a) break;
		if (ev->n1) g_hash_table_add(s->contacts, g_ascii_strdown(ev->a, -1));
		else g_hash_table_remove(s->contacts, ev->a);
		if (!s->summary) display(ev->n1 ? "CONTACT" : "REMOVED", ev->a, ev->b);
		break;
	case SFB_EV_BUDDY_LIST_END:
		s->lists++;
		break;
	case SFB_EV_BUDDY_STATUS:
		if (!ev->a) break;
		if (ev->n1) g_hash_table_add(s->presence, g_ascii_strdown(ev->a, -1));
		if (!s->summary) display("STATUS", ev->a, activity(ev->n1));
		break;
	case SFB_EV_IM:
		s->messages++;
		if (!s->summary) display(ev->n1 ? "IMPORTANT" : "IM", ev->a, ev->b);
		if (s->obey && ev->b) obey(s, ev->b);
		break;
	case SFB_EV_ACCESS:
		if (s->obey) g_print("ACCESS %s %d%s\n", ev->a ? ev->a : "-", (int) ev->n1, ev->n2 ? " automatic" : "");
		break;
	case SFB_EV_NOTIFY_ERROR:
		if (s->obey) display("PROBLEM", ev->a, ev->b);
		break;
	case SFB_EV_IM_ACCEPTED:
		if (s->obey) fate(s, "ACCEPTED", ev);
		break;
	case SFB_EV_IM_UNCONFIRMED:
		if (s->obey) fate(s, "UNCONFIRMED", ev);
		break;
	case SFB_EV_MESSAGE_ERROR:
		if (s->obey) {
			display("REASON", ev->a, ev->b);
			fate(s, "UNDELIVERED", ev);
		}
		break;
	case SFB_EV_CLIENT:
		if (!s->summary) display("CLIENT", ev->a, ev->n1 == 1 ? "BizLink" : ev->n1 == 2 ? "SkyWork" : ev->n1 == 3 ? ev->n2 == 2 ? "Skype-phone" : "Skype" : "other");
		break;
	case SFB_EV_REACTION:
		if (!s->summary) display(ev->n1 ? "CONFIRMED" : "REACTION", ev->a, ev->c);
		break;
	case SFB_EV_EDIT:
		if (!s->summary) {
			gchar *what = g_strdup_printf("%d %d %s", (int) ev->n1, (int) ev->n2, ev->c);
			display("EDIT", ev->a, what);
			g_free(what);
		}
		break;
	case SFB_EV_BUDDY_INFO:
		if (!s->summary && ev->a && !g_strcmp0(ev->b, "display_name")) display("NAME", ev->a, ev->c);
		if (!s->summary && ev->a && !g_strcmp0(ev->b, "disabled")) display("DISABLED", ev->a, NULL);
		break;
	default:
		break;
	}
}

static gboolean timeout(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

typedef struct { sfb_client *client; const gchar *who; } Reaction;

/* The first time opens the conversation, the next ones carry the reaction (see csipe.h). */
static gboolean react_again(gpointer data)
{
	Reaction *r = data;
	sfb_reaction(r->client, r->who, false, "test:0:0", "\xE2\x9D\xA4\xEF\xB8\x8F", false);
	sfb_edit(r->client, r->who, false, "test:0:1", "YQpi", 2, 0);
	/* no conversation there: an edit must not open one */
	sfb_edit(r->client, "unopened@example.org", false, "test:0:1", "YQpi", 2, 0);
	return G_SOURCE_CONTINUE;
}

static gboolean nobody_here(gpointer client) { sfb_set_idle(client, true); return G_SOURCE_REMOVE; }
static gboolean back_again(gpointer client) { sfb_set_idle(client, false); return G_SOURCE_REMOVE; }

static void iterate(Session *s, guint ms, int expected)
{
	gboolean expired = FALSE;
	guint timer = g_timeout_add(ms, timeout, &expired);
	while (s->status == expected && !expired) g_main_context_iteration(NULL, TRUE);
	if (!expired) g_source_remove(timer);
}

int main(int argc, char **argv)
{
	gint watch = 0;
	gboolean summary = FALSE, idle = FALSE, from_stdin = FALSE, kerberos = FALSE;
	gchar *probe = NULL, *poll = NULL, *react = NULL, *obeyed = NULL;
	GOptionEntry options[] = {
		{"watch", 0, 0, G_OPTION_ARG_INT, &watch, "Monitor events after sign-in", "SECONDS"},
		{"poll", 0, 0, G_OPTION_ARG_STRING, &poll, "Ask for the status of people outside the contact list (with --watch)", "URI[,URI]"},
		{"probe", 0, 0, G_OPTION_ARG_STRING, &probe, "Ask which client people use (with --watch)", "URI[,URI]"},
		{"react", 0, G_OPTION_FLAG_HIDDEN, G_OPTION_ARG_STRING, &react, "For the tests: send a reaction (with --watch)", "URI"},
		{"obey", 0, G_OPTION_FLAG_HIDDEN, G_OPTION_ARG_STRING, &obeyed, "For the tests: send what this person asks for (with --watch)", "URI"},
		{"idle", 0, G_OPTION_FLAG_HIDDEN, G_OPTION_ARG_NONE, &idle, "For the tests: leave the computer and come back (with --watch)", NULL},
		{"summary", 0, 0, G_OPTION_ARG_NONE, &summary, "Only show connection and counts", NULL},
		{"password-stdin", 0, 0, G_OPTION_ARG_NONE, &from_stdin, "Read password from a pipe", NULL},
		{"kerberos", 0, 0, G_OPTION_ARG_NONE, &kerberos, "Sign in with the Kerberos ticket of the system", NULL},
		{NULL}
	};
	GOptionContext *args = g_option_context_new("signin server port [tls|tcp]");
	g_option_context_add_main_entries(args, options, NULL);
	gboolean parsed = g_option_context_parse(args, &argc, &argv, NULL);
	g_option_context_free(args);
	if (!parsed || watch < 0 || watch > 86400) {
		g_printerr("Use --help for options. Watch duration must be 0..86400 seconds.\n");
		return 2;
	}
	Session s = {.status = 4, .summary = summary, .obey = obeyed, .said = g_ptr_array_new_with_free_func(g_free)};
	if (obeyed) sfb_im_answer_seconds = 1;
	sfb_client *client = NULL;
	int result = sign_in_client(argv, argc, from_stdin, kerberos, event, &s, &client);
	if (result) return result;
	s.contacts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	s.presence = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	s.client = client;
	sfb_client_connect(client);
	iterate(&s, 20000, 4);
	if (s.status == 4) g_printerr("TIMEOUT\n");
	if (!s.status && watch) {
		if (probe) {
			gchar **people = g_strsplit(probe, ",", 0);
			for (guint i = 0; people[i]; i++) sfb_buddy_probe(client, people[i]);
			g_strfreev(people);
		}
		if (poll) sfb_poll_status(client, g_strdelimit(poll, ",", '\n'));
		Reaction reaction = {client, react};
		guint again = 0;
		if (react) {
			react_again(&reaction);
			again = g_timeout_add(300, react_again, &reaction);
		}
		if (idle) {
			g_timeout_add(300, nobody_here, client);
			g_timeout_add(600, back_again, client);
		}
		iterate(&s, watch * 1000, 0);
		if (again) g_source_remove(again);
		GHashTableIter iter;
		gpointer uri;
		guint known = 0;
		g_hash_table_iter_init(&iter, s.contacts);
		while (g_hash_table_iter_next(&iter, &uri, NULL))
			if (g_hash_table_contains(s.presence, uri)) known++;
		g_print("SUMMARY lists=%u contacts=%u with_status=%u incoming=%u\n",
			s.lists, g_hash_table_size(s.contacts), known, s.messages);
		if (!s.status) {
			sfb_client_deregister(client);
			iterate(&s, 500, 0);
		}
	}
	sfb_client_free(client);
	g_free(probe);
	g_free(poll);
	g_free(react);
	g_free(obeyed);
	g_ptr_array_free(s.said, TRUE);
	g_hash_table_destroy(s.contacts);
	g_hash_table_destroy(s.presence);
	return s.status;
}
