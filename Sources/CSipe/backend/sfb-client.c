/*
 * macOS backend for the SIPE core: client lifecycle, public API, events,
 * status, IM, chat, notifications, user questions, search, markup. GPLv2+.
 */
#include "sfb-private.h"

#include <errno.h>
#include <stdarg.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#include "sipe-nls.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/provider.h>
#ifndef SFB_PORTABLE
#include <mach-o/dyld.h>
#endif

/* Builds with a redacted sipe.log that testers can send with a bug report:
 * macOS (~/Library/Logs/BizLink) and the Windows client
 * (%LOCALAPPDATA%\BizLink\Logs). */
#if !defined(SFB_PORTABLE) || (defined(SFB_QT_MEDIA) && defined(G_OS_WIN32))
#define SFB_LOG_FILE 1
#endif

/* ------------------------------------------------------------------ */
/* queue & events                                                      */
/* ------------------------------------------------------------------ */

static gboolean global_debug = FALSE;
static sfb_event_cb log_cb;   /* debug output carries no client: global sink */
static void *log_ctx;
static sfb_client *ask_client; /* ask_close carries no client */
static gchar *log_secret;      /* the password, removed literally from any log line */
static FILE *log_file;
static int log_error;          /* errno of the last attempt to open it */
static GMutex log_lock;        /* log_file: media threads log too */
static void log_file_open(void);
static void log_file_close(void);

#ifdef SFB_PORTABLE
/* The CLI owns the default GLib context. All calls run on its thread. */
#define SFB_MUTABLE
#define SFB_SYNC(...) do __VA_ARGS__ while (0)
#define SFB_ASYNC(...) SFB_SYNC(__VA_ARGS__)
#else
#define SFB_MUTABLE __block
#define SFB_SYNC(...) run_sync(^__VA_ARGS__)
#define SFB_ASYNC(...) dispatch_async(sfb_queue(), ^__VA_ARGS__)
dispatch_queue_t sfb_queue(void)
{
	static dispatch_queue_t q;
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		q = dispatch_queue_create("ru.sfbmac.sipe", DISPATCH_QUEUE_SERIAL);
	});
	return q;
}

#endif

void sfb_emit(sfb_client *c, sfb_event_kind kind,
	      const char *a, const char *b, const char *c_, const char *d,
	      int64_t n1, int64_t n2, void *ptr)
{
	if (!c || !c->cb) return;
	sfb_event ev = { kind, a, b, c_, d, n1, n2, ptr };
	c->cb(c->cb_ctx, &ev);
}

#ifndef SFB_PORTABLE
/* Run block on the SIPE queue synchronously, re-entrancy safe. */
static void run_sync(dispatch_block_t block)
{
	static int key;
	if (dispatch_get_specific(&key)) {
		block();
	} else {
		static dispatch_once_t once;
		dispatch_once(&once, ^{
			dispatch_queue_set_specific(sfb_queue(), &key, &key, NULL);
		});
		dispatch_sync(sfb_queue(), block);
	}
}

#endif

/* ------------------------------------------------------------------ */
/* lifecycle                                                           */
/* ------------------------------------------------------------------ */

/*
 * NTLM over SIP uses RC4 (message signing) and DES (LM key). OpenSSL 3 moved
 * both into the "legacy" provider, which is not loaded by default: without it
 * EVP_EncryptInit silently fails and the next call dereferences NULL.
 */
static gboolean crypto_ok = TRUE;

static void crypto_providers_init(void)
{
	/* a release bundle carries legacy.dylib in Contents/Frameworks/ossl-modules:
	 * the compiled-in module path points into Homebrew, absent on testers' Macs */
#ifndef SFB_PORTABLE
	char exe[4096];
	uint32_t sz = sizeof exe;
	if (_NSGetExecutablePath(exe, &sz) == 0) {
		gchar *dir = g_path_get_dirname(exe);
		gchar *mods = g_build_filename(dir, "..", "Frameworks", "ossl-modules", NULL);
		if (g_file_test(mods, G_FILE_TEST_IS_DIR))
			OSSL_PROVIDER_set_default_search_path(NULL, mods);
		g_free(mods);
		g_free(dir);
	}
#endif
	OSSL_PROVIDER *def = OSSL_PROVIDER_load(NULL, "default");
	OSSL_PROVIDER *legacy = OSSL_PROVIDER_load(NULL, "legacy");
	EVP_CIPHER *rc4 = EVP_CIPHER_fetch(NULL, "RC4", NULL);
	EVP_CIPHER *des = EVP_CIPHER_fetch(NULL, "DES-CBC", NULL);
	crypto_ok = def && legacy && rc4 && des;
	if (!crypto_ok)
		g_printerr("BizLink: OpenSSL legacy provider unavailable (default=%p legacy=%p rc4=%p des=%p)\n",
			   (void *) def, (void *) legacy, (void *) rc4, (void *) des);
	EVP_CIPHER_free(rc4);
	EVP_CIPHER_free(des);
	/* providers stay loaded for the process lifetime */
}

void sfb_global_init(void)
{
#ifdef SFB_PORTABLE
	static gsize initialized;
	if (g_once_init_enter(&initialized)) {
		crypto_providers_init();
		sipe_core_init(NULL);
		g_once_init_leave(&initialized, 1);
	}
#else
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		crypto_providers_init();
		dispatch_sync(sfb_queue(), ^{ sipe_core_init(NULL); });
	});
#endif
}

/* ---- tokens of the sign-in through a browser ---- */

struct sfb_token {
	gchar *value;
	gint64 expires;
};

static void token_free(gpointer data)
{
	struct sfb_token *token = data;
	OPENSSL_cleanse(token->value, strlen(token->value));
	g_free(token->value);
	g_free(token);
}

void sfb_client_set_token(sfb_client *c, const char *resource, const char *token, int64_t expires)
{
	SFB_SYNC({
		struct sfb_token *t = g_new0(struct sfb_token, 1);
		t->value = g_strdup(token);
		t->expires = expires;
		g_hash_table_replace(c->tokens, g_strdup(resource), t);
	});
}

/* sipe-webticket.c */
gboolean sfb_backend_browser(struct sipe_core_public *sipe_public);
gboolean sfb_backend_browser(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	return c && c->browser;
}

const gchar *sfb_backend_token(struct sipe_core_public *sipe_public, const gchar *resource, const gchar *page);
const gchar *sfb_backend_token(struct sipe_core_public *sipe_public, const gchar *resource, const gchar *page)
{
	sfb_client *c = sfb_client_of(sipe_public);
	const struct sfb_token *t = c ? g_hash_table_lookup(c->tokens, resource) : NULL;
	if (t && t->expires > time(NULL)) return t->value;
	sfb_emit(c, SFB_EV_SIGN_IN, page, resource, NULL, NULL, 0, 0, NULL);
	return NULL;
}

static sfb_client *allocate_client(const sfb_config *config, sfb_event_cb cb,
				  void *ctx, const gchar **err)
{
	struct sipe_core_public *pub;
	const gchar *login = (config->login && *config->login) ? config->login : NULL;
	const gboolean kerberos = config->auth == SFB_AUTH_KERBEROS;
	const gboolean browser = config->auth == SFB_AUTH_BROWSER;

	global_debug = config->debug;
	if (kerberos && !sfb_kerberos_ready(err)) return NULL;
	pub = sipe_core_allocate(config->signin,
				 kerberos || browser,   /* nobody has a password */
				 login,
				 config->password,
				 NULL, NULL, /* EWS email / URL: autodiscover */
				 err);
	if (!pub) return NULL;

	sfb_client *c = g_new0(sfb_client, 1);
	c->public = pub;
	c->backend.client = c;
	pub->backend_private = &c->backend;
	c->cb = cb;
	c->cb_ctx = ctx;
	c->debug = config->debug;
	c->transport = config->transport;
	/* with SSO the core itself goes from Kerberos to TLS-DSK (sip-transport.c) */
	c->auth = kerberos ? SFB_AUTH_AUTOMATIC : browser ? SFB_AUTH_TLS_DSK : config->auth;
	c->browser = browser;
	c->tokens = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, token_free);
	c->server = (config->server && *config->server) ? g_strdup(config->server) : NULL;
	c->port = (config->port && *config->port) ? g_strdup(config->port) : NULL;
	c->user_agent = (config->user_agent && *config->user_agent) ? g_strdup(config->user_agent) : NULL;
	c->activity = SIPE_ACTIVITY_AVAILABLE;
	c->valid = TRUE;
	c->next_search_token = 1;
	log_cb = cb; log_ctx = ctx;
	g_free(log_secret);
	log_secret = kerberos || browser ? NULL : g_strdup(config->password);
	if (config->debug) log_file_open();
	return c;
}

sfb_client *sfb_client_new(const sfb_config *config, sfb_event_cb cb, void *ctx,
			   const char **errmsg)
{
	SFB_MUTABLE sfb_client *result = NULL;
	SFB_MUTABLE const gchar *err = NULL;

	sfb_global_init();
	if (!crypto_ok) {
		if (errmsg) *errmsg = "OpenSSL legacy provider (RC4/DES) is not available: NTLM cannot work";
		return NULL;
	}
	SFB_SYNC({ result = allocate_client(config, cb, ctx, &err); });

	if (!result && errmsg) *errmsg = err ? err : "Invalid sign-in name";
	return result;
}

void sfb_client_connect(sfb_client *c)
{
	SFB_ASYNC({
		guint transport = c->transport;
		if (transport == SIPE_TRANSPORT_AUTO && c->server)
			transport = SIPE_TRANSPORT_TLS;
		sipe_core_transport_sip_connect(c->public, transport, c->auth,
						c->server, c->server ? c->port : NULL);
	});
}

void sfb_core_deregister(struct sipe_core_public *sipe_public);   /* vendor patch */

void sfb_client_deregister(sfb_client *c)
{
	if (!c) return;
	SFB_SYNC({
		if (c->valid) {
			SIPE_DEBUG_INFO_NOFORMAT("deregister: signing out before sleep");
			sfb_core_deregister(c->public);
		}
	});
}

void sfb_client_free(sfb_client *c)
{
	if (!c) return;
#ifdef SFB_QT_MEDIA
    media_queue_drain();
#endif
	SFB_SYNC({
		c->valid = FALSE;
		c->cb = NULL; /* no more events */
		if (log_ctx == c->cb_ctx) {
			log_cb = NULL;
			log_ctx = NULL;
			g_clear_pointer(&log_secret, g_free);
		}
		log_file_close();
		if (ask_client == c) ask_client = NULL;
        sipe_core_deallocate(c->public);
#ifdef SFB_QT_MEDIA
        /* Teardown can enqueue final stream callbacks that still check the
         * client's live-call list. Run them before releasing the client. */
        media_queue_drain();
#endif
		sfb_transports_shutdown(c);
		sfb_timers_shutdown(c);
		sfb_dns_shutdown(c);
		sfb_chats_free(c);
		sfb_buddies_free(c);
		g_list_free_full(c->groups, g_free);
		g_free(c->server);
		g_free(c->port);
		g_free(c->user_agent);
		g_hash_table_destroy(c->tokens);
		g_free(c->note);
		g_free(c);
	});
}

/* ------------------------------------------------------------------ */
/* public API → core                                                   */
/* ------------------------------------------------------------------ */

static gchar *text_to_html(const char *text)
{
	gchar *escaped = g_markup_escape_text(text ? text : "", -1);
	gchar **lines = g_strsplit(escaped, "\n", -1);
	/* "<br>" exactly: sipe_parse_html() turns only that into CRLF and drops
	 * "<br/>", which glued multi-line messages into one line for the peer. */
	gchar *html = g_strjoinv("<br>", lines);
	g_strfreev(lines);
	g_free(escaped);
	return html;
}

static gchar *normalize_uri(const char *who)
{
	gchar *lower = g_ascii_strdown(who, -1);
	gchar *uri = g_str_has_prefix(lower, "sip:") ? g_strdup(lower) : g_strconcat("sip:", lower, NULL);
	g_free(lower);
	return uri;
}

#define ASYNC(body) do { \
	if (!c) return; \
	SFB_ASYNC({ if (c->valid) { body; } }); \
} while (0)

void sfb_set_status(sfb_client *c, unsigned activity, const char *note)
{
	gchar *n = g_strdup(note);
	ASYNC({
		c->activity = activity;
		g_free(c->note);
		c->note = g_strdup(n);
		sfb_core_idle_set(c->public, FALSE, FALSE);
		sipe_core_status_set(c->public, TRUE, activity, n);
		g_free(n);
	});
}

void sfb_set_idle(sfb_client *c, bool idle)
{
	ASYNC({ sfb_core_idle_set(c->public, idle, TRUE); });
}

void sfb_set_present(sfb_client *c, bool present)
{
	ASYNC({ sfb_core_present_set(c->public, present); });
}

void sfb_set_presenting_dnd(sfb_client *c, bool on)
{
	ASYNC({ sfb_core_presenting_dnd_set(c->public, on); });
}

void sfb_im_send(sfb_client *c, const char *who, const char *plain_text, int64_t id, bool important)
{
	gchar *uri = normalize_uri(who), *html = text_to_html(plain_text);
	ASYNC({
		sfb_core_im_send(c->public, uri, html, id, important);
		g_free(uri); g_free(html);
	});
}

void sfb_im_close(sfb_client *c, const char *who)
{
	gchar *uri = normalize_uri(who);
	ASYNC({ sipe_core_im_close(c->public, uri); g_free(uri); });
}

void sfb_typing(sfb_client *c, const char *who, bool typing)
{
	gchar *uri = normalize_uri(who);
	ASYNC({ sipe_core_user_feedback_typing(c->public, uri, typing); g_free(uri); });
}

void sfb_read_receipt(sfb_client *c, const char *who, bool typing, const char *last)
{
	gchar *uri = normalize_uri(who), *mark = g_strdup(last);
	ASYNC({ sipe_core_user_read_receipt(c->public, uri, typing, mark); g_free(uri); g_free(mark); });
}

void sfb_reaction(sfb_client *c, const char *who, bool typing, const char *message,
		  const char *emoji, bool confirm)
{
	gchar *uri = normalize_uri(who), *ref = g_strdup(message), *what = g_strdup(emoji);
	ASYNC({ sipe_core_user_reaction(c->public, uri, typing, ref, what, confirm);
		g_free(uri); g_free(ref); g_free(what); });
}

void sfb_edit(sfb_client *c, const char *who, bool typing, const char *message,
	      const char *text, int revision, int answer)
{
	gchar *uri = normalize_uri(who), *ref = g_strdup(message), *what = g_strdup(text);
	ASYNC({ sipe_core_user_edit(c->public, uri, typing, ref, what, revision, answer);
		g_free(uri); g_free(ref); g_free(what); });
}

void sfb_buddy_add(sfb_client *c, const char *uri_in, const char *group_in)
{
	gchar *uri = normalize_uri(uri_in);
	gchar *group = g_strdup(group_in && *group_in ? group_in : "Other Contacts");
	ASYNC({
		if (!sipe_backend_buddy_find(c->public, uri, group))
			sipe_backend_buddy_add(c->public, uri, NULL, group);
		sipe_core_buddy_add(c->public, uri, group);
		g_free(uri); g_free(group);
	});
}

void sfb_buddy_remove(sfb_client *c, const char *uri_in, const char *group_in)
{
	gchar *uri = normalize_uri(uri_in);
	gchar *group = g_strdup(group_in);
	ASYNC({
		sipe_backend_buddy b = sipe_backend_buddy_find(c->public, uri, group);
		sipe_core_buddy_remove(c->public, uri, group);
		if (b) sipe_backend_buddy_remove(c->public, b);
		g_free(uri); g_free(group);
	});
}

void sfb_buddy_get_info(sfb_client *c, const char *uri_in)
{
	gchar *uri = normalize_uri(uri_in);
	ASYNC({ sipe_core_buddy_get_info(c->public, uri); g_free(uri); });
}

void sfb_access_set(sfb_client *c, const char *uri_in, int level)
{
	gchar *uri = normalize_uri(uri_in);
	ASYNC({ sfb_core_access_set(c->public, uri, level); g_free(uri); });
}

void sfb_peer_probe(struct sipe_core_public *sipe_public, const gchar *uri); /* sip-transport.c */
void sfb_buddy_probe(sfb_client *c, const char *uri_in)
{
	gchar *uri = normalize_uri(uri_in);
	ASYNC({ sfb_peer_probe(c->public, uri); g_free(uri); });
}

void sfb_poll_presence(struct sipe_core_public *sipe_public, gchar **uris); /* sipe-notify.c */
void sfb_poll_status(sfb_client *c, const char *uris_in)
{
	gchar **uris = g_strsplit(uris_in, "\n", 100);
	for (guint i = 0; uris[i]; i++) {
		gchar *uri = normalize_uri(uris[i]);
		g_free(uris[i]);
		uris[i] = uri;
	}
	ASYNC({ sfb_poll_presence(c->public, uris); g_strfreev(uris); });
}

void sfb_backend_peer_name(struct sipe_core_public *sipe_public, const gchar *uri, const gchar *name);
void sfb_backend_peer_name(struct sipe_core_public *sipe_public, const gchar *uri, const gchar *name)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_INFO, uri, "display_name", name, NULL, 0, 0, NULL);
}

void sfb_backend_peer_disabled(struct sipe_core_public *sipe_public, const gchar *uri);
void sfb_backend_peer_disabled(struct sipe_core_public *sipe_public, const gchar *uri)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_INFO, uri, "disabled", "1", NULL, 0, 0, NULL);
}

void sfb_backend_peer_mobile(struct sipe_core_public *sipe_public, const gchar *uri, gboolean mobile, gboolean no_device);
void sfb_backend_peer_mobile(struct sipe_core_public *sipe_public, const gchar *uri, gboolean mobile, gboolean no_device)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_INFO, uri, "on_mobile", mobile ? "1" : "", NULL, no_device ? 1 : 0, 0, NULL);
}

int64_t sfb_search(sfb_client *c, const char *given_name, const char *surname,
		   const char *email, const char *sipid, const char *company)
{
	SFB_MUTABLE int64_t token = 0;
	if (!c) return 0;
	gchar *g = g_strdup(given_name), *s = g_strdup(surname), *e = g_strdup(email),
	      *u = g_strdup(sipid), *co = g_strdup(company);
	SFB_SYNC({ token = c->next_search_token++; });
	/* not ASYNC(): its "return;" does not fit a function returning a value */
	SFB_ASYNC({
		if (c->valid)
			sipe_core_buddy_search(c->public,
					       (struct sipe_backend_search_token *) GINT_TO_POINTER((gint) token),
					       g, s, e, u, co, NULL);
		g_free(g); g_free(s); g_free(e); g_free(u); g_free(co);
	});
	return token;
}

void sfb_core_buddy_search_text(struct sipe_core_public *sipe_public,
				struct sipe_backend_search_token *token, const gchar *text);

int64_t sfb_search_text(sfb_client *c, const char *text)
{
	SFB_MUTABLE int64_t token = 0;
	if (!c || !text) return 0;
	gchar *t = g_strdup(text);
	SFB_SYNC({ token = c->next_search_token++; });
	SFB_ASYNC({
		if (c->valid)
			sfb_core_buddy_search_text(c->public,
						   (struct sipe_backend_search_token *) GINT_TO_POINTER((gint) token), t);
		g_free(t);
	});
	return token;
}

void sfb_ask_reply(sfb_client *c, void *key, bool accepted)
{
	ASYNC({ sipe_core_user_ask_cb(key, accepted); });
}

static struct sfb_chat *chat_lookup(sfb_client *c, void *chat)
{
	return g_list_find(c->chats, chat) ? chat : NULL;
}

void sfb_chat_new_with(sfb_client *c, const char *first_uri)
{
	gchar *uri = normalize_uri(first_uri);
	ASYNC({ sipe_core_buddy_new_chat(c->public, uri); g_free(uri); });
}

void sfb_chat_invite(sfb_client *c, void *chat, const char *uri_in)
{
	gchar *uri = normalize_uri(uri_in);
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sipe_core_chat_invite(c->public, ch->session, uri);
		g_free(uri);
	});
}

void sfb_chat_send(sfb_client *c, void *chat, const char *plain_text)
{
	gchar *html = text_to_html(plain_text);
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sipe_core_chat_send(c->public, ch->session, html);
		g_free(html);
	});
}

void sfb_core_conf_join(struct sipe_core_public *sipe_public, const gchar *link, gboolean audio);

void sfb_conf_join(sfb_client *c, const char *link, bool audio)
{
	if (!c || !link) return;
	gchar *l = g_strdup(link);
	ASYNC({
		sfb_core_conf_join(c->public, l, audio);
		g_free(l);
	});
}

void sfb_core_conf_new(struct sipe_core_public *sipe_public, gboolean audio);

void sfb_conf_new(sfb_client *c, bool audio)
{
	if (!c) return;
	ASYNC({ sfb_core_conf_new(c->public, audio); });
}

void sfb_core_conf_plan(struct sipe_core_public *sipe_public, const gchar *subject,
			gint64 expires, gint64 token);

void sfb_conf_plan(sfb_client *c, const char *subject_in, int64_t expires, int64_t token)
{
	if (!c) return;
	gchar *subject = g_strdup(subject_in);
	ASYNC({
		sfb_core_conf_plan(c->public, subject, expires, token);
		g_free(subject);
	});
}

void sfb_core_conf_mute(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who);
void sfb_core_conf_role(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who, gboolean presenter);
void sfb_core_conf_remove(struct sipe_core_public *sipe_public,
			  struct sipe_chat_session *chat_session, const gchar *who);
void sfb_core_conf_lock(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, gboolean locked);

void sfb_conf_mute(sfb_client *c, void *chat, const char *uri_in)
{
	if (!c || !uri_in) return;
	gchar *uri = normalize_uri(uri_in);
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sfb_core_conf_mute(c->public, ch->session, uri);
		g_free(uri);
	});
}

void sfb_conf_role(sfb_client *c, void *chat, const char *uri_in, bool presenter)
{
	if (!c || !uri_in) return;
	gchar *uri = normalize_uri(uri_in);
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sfb_core_conf_role(c->public, ch->session, uri, presenter);
		g_free(uri);
	});
}

void sfb_conf_remove(sfb_client *c, void *chat, const char *uri_in)
{
	if (!c || !uri_in) return;
	gchar *uri = normalize_uri(uri_in);
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sfb_core_conf_remove(c->public, ch->session, uri);
		g_free(uri);
	});
}

void sfb_conf_lock(sfb_client *c, void *chat, bool locked)
{
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sfb_core_conf_lock(c->public, ch->session, locked);
	});
}

#ifdef HAVE_VV
void sfb_core_conf_call(struct sipe_core_public *sipe_public, const gchar *who);

void sfb_call_in_new_chat(sfb_client *c, const char *uri_in)
{
	if (!c || !uri_in) return;
	gchar *uri = normalize_uri(uri_in);
	ASYNC({ sfb_core_conf_call(c->public, uri); g_free(uri); });
}

void sfb_conf_audio(sfb_client *c, void *chat)
{
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sipe_core_media_connect_conference(c->public, ch->session);
	});
}

#endif
void sfb_chat_leave(sfb_client *c, void *chat)
{
	ASYNC({
		struct sfb_chat *ch = chat_lookup(c, chat);
		if (ch) sipe_core_chat_leave(c->public, ch->session);
	});
}

/* ------------------------------------------------------------------ */
/* backend: version, debug, settings                                   */
/* ------------------------------------------------------------------ */

gchar *sipe_backend_version(void)
{
	return g_strdup("BizLink 0.2");
}

gboolean sipe_backend_debug_enabled(void)
{
	return global_debug;
}


/* ---- log redaction & file ------------------------------------------ */

static gchar *redact(const gchar *msg)
{
	static GRegex *auth, *pw, *assertion, *cookie;
	static gsize once;
	if (g_once_init_enter(&once)) {
		/* Authorization / Proxy-Authorization: keep scheme, drop credentials */
		auth = g_regex_new("^((?:Proxy-)?Authorization:\\s*\\S+).*$",
				   G_REGEX_RAW | G_REGEX_CASELESS | G_REGEX_MULTILINE, 0, NULL);
		/* SOAP cleartext password and the keys next to it (sipe-svc.c) */
		pw = g_regex_new("(<(?:\\w+:)?(?:Password|BinarySecret|BinarySecurityToken)\\b[^>]*>)[^<]*(</)",
				 G_REGEX_RAW | G_REGEX_CASELESS, 0, NULL);
		/* web tickets: bearer SAML assertions */
		assertion = g_regex_new("<(?:\\w+:)?Assertion\\b.*?</(?:\\w+:)?Assertion>",
					G_REGEX_RAW | G_REGEX_CASELESS | G_REGEX_DOTALL, 0, NULL);
		cookie = g_regex_new("^((?:Set-)?Cookie:|X-MS-WebTicket:).*$",
				     G_REGEX_RAW | G_REGEX_CASELESS | G_REGEX_MULTILINE, 0, NULL);
		g_once_init_leave(&once, 1);
	}
	/* RAW: log lines may carry non-UTF-8 bodies (e.g. windows-1251 error pages).
	 * Any failure yields a placeholder, never the unredacted text. */
	const gchar *fail = "[log line dropped: redaction failed]";
	if (!auth || !pw || !assertion || !cookie) return g_strdup(fail);
	gchar *a = g_regex_replace(auth, msg, -1, 0, "\\1 [redacted]", 0, NULL);
	gchar *b = a ? g_regex_replace(pw, a, -1, 0, "\\1[redacted]\\2", 0, NULL) : NULL;
	gchar *c = b ? g_regex_replace_literal(assertion, b, -1, 0, "<Assertion>[redacted]</Assertion>", 0, NULL) : NULL;
	gchar *d = c ? g_regex_replace(cookie, c, -1, 0, "\\1 [redacted]", 0, NULL) : NULL;
	g_free(a); g_free(b); g_free(c);
	if (!d) return g_strdup(fail);
	if (log_secret && *log_secret && strstr(d, log_secret)) {
		gchar **parts = g_strsplit(d, log_secret, -1);
		g_free(d);
		d = g_strjoinv("[redacted]", parts);
		g_strfreev(parts);
	}
	return d;
}

static void log_file_close(void)
{
	g_mutex_lock(&log_lock);
	if (log_file) fclose(log_file);
	log_file = NULL;
	g_mutex_unlock(&log_lock);
}

const char *sfb_log_dir(void)
{
#ifdef SFB_LOG_FILE
	static gsize dir;
	if (g_once_init_enter(&dir)) {
		/* BIZLINK_LOG_DIR keeps tests away from the user's own log */
		const gchar *override = g_getenv("BIZLINK_LOG_DIR");
#ifdef G_OS_WIN32
		/* %LOCALAPPDATA%\BizLink\Logs */
		gchar *path = override && *override ? g_strdup(override)
			: g_build_filename(g_get_user_data_dir(), "BizLink", "Logs", NULL);
#else
		gchar *path = override && *override ? g_strdup(override)
			: g_build_filename(g_get_home_dir(), "Library", "Logs", "BizLink", NULL);
#endif
		g_once_init_leave(&dir, (gsize) path);
	}
	return (const char *) dir;
#else
	return NULL;
#endif
}

int sfb_log_error(void)
{
	g_mutex_lock(&log_lock);
	const int error = log_error;
	g_mutex_unlock(&log_lock);
	return error;
}

/* Does nothing when the log is open already. */
static void log_file_open(void)
{
#ifdef SFB_LOG_FILE
	g_mutex_lock(&log_lock);
	if (log_file) {
		g_mutex_unlock(&log_lock);
		return;
	}
	const gchar *dir = sfb_log_dir();
	g_mkdir_with_parents(dir, 0700);
	gchar *path = g_build_filename(dir, "sipe.log", NULL);
	/* A new log once per app launch, the previous one kept as sipe.prev.log.
	 * A reconnect within the same launch appends: rotating there pushed what
	 * led up to the disconnect out of sipe.log (and, after a second
	 * reconnect, out of sipe.prev.log too). Past 50 MB it rotates anyway. */
	static gboolean opened_before;
	GStatBuf st;
	gboolean append = opened_before && g_stat(path, &st) == 0 &&
			  st.st_size < 50 * 1024 * 1024;
	opened_before = TRUE;
	if (!append) {
		gchar *prev = g_build_filename(dir, "sipe.prev.log", NULL);
		(void) g_remove(prev);   /* Windows does not rename over a file */
		(void) g_rename(path, prev);
		g_free(prev);
	}
	errno = 0;
	int fd = g_open(path, O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0600);
	log_file = fd >= 0 ? fdopen(fd, append ? "a" : "w") : NULL;
	log_error = log_file ? 0 : errno ? errno : EIO;
	if (log_file && append)
		fputs("\n---------------- reconnect ----------------\n", log_file);
	g_free(path);
	g_mutex_unlock(&log_lock);
#endif
}

static void set_debug(gboolean on)
{
	global_debug = on;
	if (!on) log_file_close();
	else if (log_cb) log_file_open();   /* signed in; otherwise the sign-in opens it */
}

void sfb_set_debug(int on)
{
	const gboolean value = on != 0;
	SFB_ASYNC({ set_debug(value); });
}

void sipe_backend_debug_literal(sipe_debug_level level, const gchar *msg);
void sfb_log(const char *text)
{
	if (text) sipe_backend_debug_literal(SIPE_DEBUG_LEVEL_INFO, text);
}

void sipe_backend_debug_literal(sipe_debug_level level, const gchar *msg)
{
	if (level < SIPE_DEBUG_LEVEL_INFO || global_debug) {
		gchar *safe = redact(msg ? msg : "");
		g_mutex_lock(&log_lock);
		if (log_file) {
			GDateTime *now = g_date_time_new_now_local();
			gchar *ts = g_date_time_format(now, "%H:%M:%S.%f");
			fprintf(log_file, "%s [%d] %s\n", ts, level, safe);
			fflush(log_file);
			g_free(ts);
			g_date_time_unref(now);
		}
		g_mutex_unlock(&log_lock);
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
		/* no client (shutting down): only errors go to stderr */
		const gboolean print = level < SIPE_DEBUG_LEVEL_INFO;
#else
		const gboolean print = TRUE;
#endif
		if (log_cb) {
			sfb_event ev = { SFB_EV_LOG, safe, NULL, NULL, NULL, level, 0, NULL };
			log_cb(log_ctx, &ev);
		} else if (print) {
			g_printerr("[sipe %d] %s\n", level, safe);
		}
		g_free(safe);
	}
}

void sipe_backend_debug(sipe_debug_level level, const gchar *format, ...)
{
	if (level >= SIPE_DEBUG_LEVEL_INFO && !global_debug) return;
	va_list ap;
	va_start(ap, format);
	gchar *msg = g_strdup_vprintf(format, ap);
	va_end(ap);
	sipe_backend_debug_literal(level, msg);
	g_free(msg);
}

const gchar *sipe_backend_setting(struct sipe_core_public *sipe_public, sipe_setting type)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!c) return NULL;
	switch (type) {
	case SIPE_SETTING_USER_AGENT: return c->user_agent;
	default: return NULL;
	}
}

void sfb_backend_ews_found(struct sipe_core_public *sipe_public, const gchar *ews_url, const gchar *email);
void sfb_backend_ews_found(struct sipe_core_public *sipe_public, const gchar *ews_url, const gchar *email)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (c) sfb_emit(c, SFB_EV_EWS, ews_url, email, NULL, NULL, 0, 0, NULL);
}

/* ------------------------------------------------------------------ */
/* backend: connection                                                 */
/* ------------------------------------------------------------------ */

void sipe_backend_connection_completed(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!c) return;
	c->connected = TRUE;
	/* sip_name is only the user part: report the full own URI */
	gchar *self = g_strdup_printf("sip:%s@%s", sipe_public->sip_name, sipe_public->sip_domain);
	sfb_emit(c, SFB_EV_CONNECTED, self, NULL, NULL, NULL, 0, 0, NULL);
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit_cached_self_photo(c, self);
#endif
	g_free(self);
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	/* Subsequent status events only fire when the initial activity changes. */
	sfb_emit(c, SFB_EV_SELF_STATUS, c->note, NULL, NULL, NULL, c->activity, 0, NULL);
#endif
}

#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
void sfb_im_accepted(struct sipe_core_public *pub, const gchar *peer,
                     const gchar *method, int code, gint64 id)
{
	sfb_emit(sfb_client_of(pub), SFB_EV_IM_ACCEPTED, peer, method, NULL, NULL, code, id, NULL);
}

void sfb_im_unconfirmed(struct sipe_core_public *pub, const gchar *peer, gint64 id)
{
	sfb_emit(sfb_client_of(pub), SFB_EV_IM_UNCONFIRMED, peer, NULL, NULL, NULL, 0, id, NULL);
}
#endif

void sipe_backend_connection_error(struct sipe_core_public *sipe_public,
				   sipe_connection_error error, const gchar *msg)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!c || !c->valid) return;
	c->valid = FALSE; /* like purple: connection is dead, core must not continue */
	sfb_emit(c, SFB_EV_CONNECTION_ERROR, msg, NULL, NULL, NULL, error, 0, NULL);
}

gboolean sipe_backend_connection_is_disconnecting(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	return !c || !c->valid;
}

gboolean sipe_backend_connection_is_valid(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	return c && c->valid;
}

/* ------------------------------------------------------------------ */
/* backend: status                                                     */
/* ------------------------------------------------------------------ */

guint sipe_backend_status(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	return c ? c->activity : SIPE_ACTIVITY_UNSET;
}

gboolean sipe_backend_status_changed(struct sipe_core_public *sipe_public,
				     guint activity, const gchar *message)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!c) return FALSE;
	return c->activity != activity || !sipe_strequal(c->note, message);
}

void sipe_backend_status_and_note(struct sipe_core_public *sipe_public,
				  guint activity, const gchar *message)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!c) return;
	c->activity = activity;
	g_free(c->note);
	c->note = g_strdup(message);
	sfb_emit(c, SFB_EV_SELF_STATUS, message, NULL, NULL, NULL, activity, 0, NULL);
}

/* ------------------------------------------------------------------ */
/* backend: IM, typing, notifications, questions                       */
/* ------------------------------------------------------------------ */

void sfb_im_message(struct sipe_core_public *sipe_public,
		    const gchar *from, const gchar *html, gboolean important);
void sfb_im_message(struct sipe_core_public *sipe_public,
		    const gchar *from, const gchar *html, gboolean important)
{
	sfb_client *c = sfb_client_of(sipe_public);
	gchar *text = sfb_html_to_text(html);
	sfb_emit(c, SFB_EV_IM, from, text, html, NULL, important, time(NULL), NULL);
	g_free(text);
}

void sipe_backend_im_message(struct sipe_core_public *sipe_public,
			     const gchar *from, const gchar *html)
{
	sfb_im_message(sipe_public, from, html, FALSE);
}

void sipe_backend_im_topic(struct sipe_core_public *sipe_public,
			   const gchar *with, const gchar *topic)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_IM_TOPIC, with, topic, NULL, NULL, 0, 0, NULL);
}

void sipe_backend_user_feedback_typing(struct sipe_core_public *sipe_public, const gchar *from)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_TYPING, from, NULL, NULL, NULL, 1, 0, NULL);
}

void sipe_backend_user_feedback_typing_stop(struct sipe_core_public *sipe_public, const gchar *from)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_TYPING, from, NULL, NULL, NULL, 0, 0, NULL);
}

void sfb_backend_peer_agent(struct sipe_core_public *sipe_public, const gchar *uri, guint kind, guint guess);
void sfb_backend_peer_agent(struct sipe_core_public *sipe_public, const gchar *uri, guint kind, guint guess)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_CLIENT, uri, NULL, NULL, NULL, kind, guess, NULL);
#else
	(void) sipe_public; (void) uri; (void) bizlink;
#endif
}

void sipe_backend_user_read(struct sipe_core_public *sipe_public, const gchar *from, const gchar *last)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_READ, from, last, NULL, NULL, 0, 0, NULL);
#else
	(void) sipe_public; (void) from; (void) last;
#endif
}

void sipe_backend_user_reaction(struct sipe_core_public *sipe_public, const gchar *from,
				const gchar *message, const gchar *emoji, gboolean confirm)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_REACTION, from, message, emoji, NULL, confirm ? 1 : 0, 0, NULL);
#else
	(void) sipe_public; (void) from; (void) message; (void) emoji; (void) confirm;
#endif
}

void sipe_backend_user_edit(struct sipe_core_public *sipe_public, const gchar *from,
			    const gchar *message, const gchar *text, int revision, int answer)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_EDIT, from, message, text, NULL, answer, revision, NULL);
#else
	(void) sipe_public; (void) from; (void) message; (void) text; (void) revision; (void) answer;
#endif
}

void sfb_im_undelivered(struct sipe_core_public *pub, const gchar *peer,
			const gchar *text, gint64 id)
{
	sfb_emit(sfb_client_of(pub), SFB_EV_MESSAGE_ERROR, peer, text, NULL, NULL, 0, id, NULL);
}

void sipe_backend_notify_message_error(struct sipe_core_public *sipe_public,
				       struct sipe_backend_chat_session *backend_session,
				       const gchar *who, const gchar *message)
{
	gchar *text = sfb_html_to_text(message);
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_MESSAGE_ERROR, who, text, NULL, NULL, 0, 0, backend_session);
	g_free(text);
}

void sipe_backend_notify_message_info(struct sipe_core_public *sipe_public,
				      struct sipe_backend_chat_session *backend_session,
				      const gchar *who, const gchar *message)
{
	gchar *text = sfb_html_to_text(message);
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_MESSAGE_INFO, who, text, NULL, NULL, 0, 0, backend_session);
	g_free(text);
}

void sipe_backend_notify_error(struct sipe_core_public *sipe_public,
			       const gchar *title, const gchar *msg)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_NOTIFY_ERROR, title, msg, NULL, NULL, 0, 0, NULL);
}


void sipe_backend_user_ask(struct sipe_core_public *sipe_public, const gchar *message,
			   const gchar *accept_label, const gchar *decline_label, gpointer key)
{
	ask_client = sfb_client_of(sipe_public);
	sfb_emit(ask_client, SFB_EV_ASK, message, accept_label, decline_label, NULL, 0, 0, key);
}

void sipe_backend_user_ask_choice(struct sipe_core_public *sipe_public, const gchar *message,
				  SIPE_UNUSED_PARAMETER GSList *choices, gpointer key)
{
	/* Multi-choice questions are rare (access level dialogs): decline for now. */
	SIPE_DEBUG_INFO("user_ask_choice not supported yet: %s", message);
	sipe_core_user_ask_choice_cb(key, SIPE_CHOICE_CANCELLED);
	(void) sipe_public;
}

void sipe_backend_user_close_ask(gpointer key)
{
	if (ask_client && ask_client->valid)
		sfb_emit(ask_client, SFB_EV_ASK_CLOSE, NULL, NULL, NULL, NULL, 0, 0, key);
}

/* ------------------------------------------------------------------ */
/* backend: search                                                     */
/* ------------------------------------------------------------------ */

struct sipe_backend_search_results {
	sfb_client *client;
	int64_t token;
};

void sipe_backend_search_failed(struct sipe_core_public *sipe_public,
				struct sipe_backend_search_token *token, const gchar *msg)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_SEARCH_DONE, msg, NULL, NULL, NULL,
		 GPOINTER_TO_INT(token), 1, NULL);
}

struct sipe_backend_search_results *sipe_backend_search_results_start(
	struct sipe_core_public *sipe_public, struct sipe_backend_search_token *token)
{
	struct sipe_backend_search_results *r = g_new0(struct sipe_backend_search_results, 1);
	r->client = sfb_client_of(sipe_public);
	r->token = GPOINTER_TO_INT(token);
	return r;
}

void sipe_backend_search_results_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public,
				     struct sipe_backend_search_results *results,
				     const gchar *uri, const gchar *name, const gchar *company,
				     SIPE_UNUSED_PARAMETER const gchar *country, const gchar *email)
{
	sfb_emit(results->client, SFB_EV_SEARCH_RESULT, uri, name, company, email, results->token, 0, NULL);
}

void sipe_backend_search_results_finalize(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public,
					  struct sipe_backend_search_results *results,
					  const gchar *description, SIPE_UNUSED_PARAMETER gboolean more)
{
	sfb_emit(results->client, SFB_EV_SEARCH_DONE, description, NULL, NULL, NULL, results->token, 0, NULL);
	g_free(results);
}

/* ------------------------------------------------------------------ */
/* backend: group chat (persistent chat rooms) — not exposed yet        */
/* ------------------------------------------------------------------ */

void sipe_backend_groupchat_room_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public,
				     const gchar *uri, SIPE_UNUSED_PARAMETER const gchar *name,
				     SIPE_UNUSED_PARAMETER const gchar *description,
				     SIPE_UNUSED_PARAMETER guint users, SIPE_UNUSED_PARAMETER guint32 flags)
{
	SIPE_DEBUG_INFO("groupchat room: %s", uri);
}

void sipe_backend_groupchat_room_terminate(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public) {}

/* ------------------------------------------------------------------ */
/* backend: multi-party chat                                           */
/* ------------------------------------------------------------------ */

#define CHAT(bs) ((struct sfb_chat *)(bs))

/* registry chat -> client: backend chat callbacks carry no core pointer */
static GHashTable *chat_clients;

static sfb_client *chat_owner(struct sfb_chat *ch)
{
	return chat_clients ? g_hash_table_lookup(chat_clients, ch) : NULL;
}

struct sipe_backend_chat_session *sipe_backend_chat_create(struct sipe_core_public *sipe_public,
							   struct sipe_chat_session *session,
							   const gchar *title, const gchar *nick)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_chat *ch = g_new0(struct sfb_chat, 1);
	ch->session = session;
	ch->title = g_strdup(title);
	ch->nick = g_strdup(nick);
	ch->members = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	c->chats = g_list_append(c->chats, ch);
	if (!chat_clients) chat_clients = g_hash_table_new(g_direct_hash, g_direct_equal);
	g_hash_table_insert(chat_clients, ch, c);
	sfb_emit(c, SFB_EV_CHAT_OPEN, title, nick, session ? sipe_core_chat_id(sipe_public, session) : NULL, NULL,
		 session ? sipe_core_chat_type(session) : 0, 0, ch);
	return (struct sipe_backend_chat_session *) ch;
}

void sipe_backend_chat_add(struct sipe_backend_chat_session *bs, const gchar *uri,
			   SIPE_UNUSED_PARAMETER gboolean is_new)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	g_hash_table_insert(ch->members, g_strdup(uri), GINT_TO_POINTER(0));
	sfb_emit(chat_owner(ch), SFB_EV_CHAT_MEMBER, uri, NULL, NULL, NULL, 1, 0, ch);
}

void sipe_backend_chat_remove(struct sipe_backend_chat_session *bs, const gchar *uri)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	g_hash_table_remove(ch->members, uri);
	sfb_emit(chat_owner(ch), SFB_EV_CHAT_MEMBER, uri, NULL, NULL, NULL, 0, 0, ch);
}

gboolean sipe_backend_chat_find(struct sipe_backend_chat_session *bs, const gchar *uri)
{
	return bs && g_hash_table_contains(CHAT(bs)->members, uri);
}

gboolean sipe_backend_chat_is_operator(struct sipe_backend_chat_session *bs, const gchar *uri)
{
	return bs && GPOINTER_TO_INT(g_hash_table_lookup(CHAT(bs)->members, uri)) != 0;
}

void sipe_backend_chat_operator(struct sipe_backend_chat_session *bs, const gchar *uri)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	g_hash_table_insert(ch->members, g_strdup(uri), GINT_TO_POINTER(1));
	sfb_emit(chat_owner(ch), SFB_EV_CHAT_MEMBER, uri, NULL, NULL, NULL, 2, 0, ch);
}

void sipe_backend_chat_message(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public,
			       struct sipe_backend_chat_session *bs, const gchar *from,
			       time_t when, const gchar *html)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	gchar *text = sfb_html_to_text(html);
	sfb_emit(chat_owner(ch), SFB_EV_CHAT_MESSAGE, from, text, html, NULL, 0,
		 when ? when : time(NULL), ch);
	g_free(text);
}

/* From the roster of a meeting (vendor patch in sipe-conf.c): who shows a screen.
 * Without `who` the list begins anew; after the roster comes the second call. */
void sfb_conf_presenting(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenting);
void sfb_conf_presenting(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenting)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	if (!who) {
		g_slist_free_full(ch->presenters, g_free);
		ch->presenters = NULL;
		return;
	}
	GSList *l = ch->presenters;
	while (l && g_ascii_strcasecmp(l->data, who)) l = l->next;
	if (presenting && !l) {
		ch->presenters = g_slist_append(ch->presenters, g_strdup(who));
	} else if (!presenting && l) {
		g_free(l->data);
		ch->presenters = g_slist_delete_link(ch->presenters, l);
	}
}

/* From the roster too: who is in the meeting, with the chat or without it.
 * Without `who` the list begins anew. */
void sfb_conf_attendee(struct sipe_backend_chat_session *bs, const gchar *who, const gchar *name,
		       gboolean present, gboolean audio, gboolean camera, gboolean muted,
		       guint32 audio_id, guint32 video_id);
void sfb_conf_attendee(struct sipe_backend_chat_session *bs, const gchar *who, const gchar *name,
		       gboolean present, gboolean audio, gboolean camera, gboolean muted,
		       guint32 audio_id, guint32 video_id)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	struct sfb_chat *ch = CHAT(bs);
	if (ch) sfb_emit(chat_owner(ch), SFB_EV_CHAT_ATTENDEE, who, name, NULL, NULL,
			 !present ? 0 : SFB_ATTENDEE_THERE | (audio ? SFB_ATTENDEE_AUDIO : 0) |
					(camera ? SFB_ATTENDEE_CAMERA : 0) | (muted ? SFB_ATTENDEE_MUTED : 0),
			 (int64_t) ((guint64) audio_id << 32 | video_id), ch);
#else
	(void) bs; (void) who; (void) name; (void) present; (void) audio;
	(void) camera; (void) muted; (void) audio_id; (void) video_id;
#endif
}

/* The answer to sfb_conf_plan() (vendor patch in sipe-conf.c) */
void sfb_conf_planned(struct sipe_core_public *sipe_public, gint64 token,
		      const gchar *uri, const gchar *link, const gchar *error);
void sfb_conf_planned(struct sipe_core_public *sipe_public, gint64 token,
		      const gchar *uri, const gchar *link, const gchar *error)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_CONF_PLANNED, uri, link, error, NULL, token, 0, NULL);
#else
	(void) sipe_public; (void) token; (void) uri; (void) link; (void) error;
#endif
}

/* From the description of a meeting (vendor patch in sipe-conf.c): its web address. */
void sfb_conf_link(struct sipe_backend_chat_session *bs, const gchar *link);
void sfb_conf_link(struct sipe_backend_chat_session *bs, const gchar *link)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	struct sfb_chat *ch = CHAT(bs);
	if (ch && link) sfb_emit(chat_owner(ch), SFB_EV_CHAT_LINK, link, NULL, NULL, NULL, 0, 0, ch);
#else
	(void) bs; (void) link;
#endif
}

/* From the roster of a meeting (vendor patch in sipe-conf.c) */
void sfb_conf_role_told(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenter);
void sfb_conf_role_told(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenter)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	struct sfb_chat *ch = CHAT(bs);
	if (ch) sfb_emit(chat_owner(ch), SFB_EV_CHAT_ROLE, who, NULL, NULL, NULL, presenter ? 1 : 0, 0, ch);
#else
	(void) bs; (void) who; (void) presenter;
#endif
}

void sfb_conf_lock_told(struct sipe_backend_chat_session *bs, gboolean locked);
void sfb_conf_lock_told(struct sipe_backend_chat_session *bs, gboolean locked)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	struct sfb_chat *ch = CHAT(bs);
	if (ch) sfb_emit(chat_owner(ch), SFB_EV_CHAT_LOCKED, NULL, NULL, NULL, NULL, locked ? 1 : 0, 0, ch);
#else
	(void) bs; (void) locked;
#endif
}

void sfb_conf_presenters_told(struct sipe_backend_chat_session *bs);
void sfb_conf_presenters_told(struct sipe_backend_chat_session *bs)
{
#ifdef SFB_RDP
	sfb_client *c = bs ? chat_owner(CHAT(bs)) : NULL;
	if (c) sfb_appshare_meeting_check(c, CHAT(bs));
#else
	(void) bs;
#endif
}

void sipe_backend_chat_topic(struct sipe_backend_chat_session *bs, const gchar *topic)
{
	struct sfb_chat *ch = CHAT(bs);
	if (ch) sfb_emit(chat_owner(ch), SFB_EV_CHAT_TOPIC, topic, NULL, NULL, NULL, 0, 0, ch);
}

void sipe_backend_chat_rejoin(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public,
			      struct sipe_backend_chat_session *bs, const gchar *nick, const gchar *title)
{
	struct sfb_chat *ch = CHAT(bs);
	if (!ch) return;
	g_free(ch->nick); ch->nick = g_strdup(nick);
	g_free(ch->title); ch->title = g_strdup(title);
	g_hash_table_remove_all(ch->members);
	sfb_conf_presenting(bs, NULL, FALSE);
	sfb_emit(chat_owner(ch), SFB_EV_CHAT_OPEN, title, nick, NULL, NULL, 0, 0, ch);
}

void sipe_backend_chat_rejoin_all(struct sipe_core_public *sipe_public)
{
	sfb_client *c = sfb_client_of(sipe_public);
	for (GList *l = c ? c->chats : NULL; l; l = l->next)
		sipe_core_chat_rejoin(sipe_public, ((struct sfb_chat *) l->data)->session);
}

void sipe_backend_chat_show(SIPE_UNUSED_PARAMETER struct sipe_backend_chat_session *bs) {}

void sipe_backend_chat_close(struct sipe_backend_chat_session *bs)
{
	struct sfb_chat *ch = CHAT(bs);
#ifdef SFB_RDP
	if (ch && chat_owner(ch)) sfb_appshare_meeting_closed(chat_owner(ch), ch);
#endif
	if (ch) sfb_emit(chat_owner(ch), SFB_EV_CHAT_CLOSED, NULL, NULL, NULL, NULL, 0, 0, ch);
}

static void chat_free(struct sfb_chat *ch)
{
	if (chat_clients) g_hash_table_remove(chat_clients, ch);
	g_hash_table_destroy(ch->members);
	g_slist_free_full(ch->presenters, g_free);
	g_free(ch->screen_for);
	g_free(ch->title);
	g_free(ch->nick);
	g_free(ch);
}

void sipe_backend_chat_session_destroy(struct sipe_backend_chat_session *bs)
{
	struct sfb_chat *ch = CHAT(bs);
	sfb_client *c = ch ? chat_owner(ch) : NULL;
	/* Lookup does not dereference the handle. Ignore callbacks for handles
	 * already released by client teardown. */
	if (!c) return;
#ifdef SFB_RDP
	sfb_appshare_meeting_closed(c, ch);
#endif
	sfb_emit(c, SFB_EV_CHAT_CLOSED, NULL, NULL, NULL, NULL, 0, 0, ch);
	c->chats = g_list_remove(c->chats, ch);
	chat_free(ch);
}

void sfb_chats_free(sfb_client *c)
{
	g_list_free_full(c->chats, (GDestroyNotify) chat_free);
	c->chats = NULL;
}

/* ------------------------------------------------------------------ */
/* backend: markup                                                     */
/* ------------------------------------------------------------------ */

gchar *sfb_html_to_text(const gchar *html)
{
	if (!html) return g_strdup("");
	GString *out = g_string_sized_new(strlen(html));
	const gchar *p = html;
	while (*p) {
		if (*p == '<') {
			const gchar *end = strchr(p, '>');
			if (!end) break;
			gchar *tag = g_ascii_strdown(p + 1, end - p - 1);
			if (g_str_has_prefix(tag, "br") || g_str_has_prefix(tag, "/p") ||
			    g_str_has_prefix(tag, "/div"))
				g_string_append_c(out, '\n');
			g_free(tag);
			p = end + 1;
		} else if (*p == '&') {
			static const struct { const char *ent; const char *rep; } ents[] = {
				{ "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" },
				{ "&quot;", "\"" }, { "&apos;", "'" }, { "&#39;", "'" }, { "&nbsp;", " " },
			};
			gboolean done = FALSE;
			for (guint i = 0; i < G_N_ELEMENTS(ents); i++) {
				size_t n = strlen(ents[i].ent);
				if (g_ascii_strncasecmp(p, ents[i].ent, n) == 0) {
					g_string_append(out, ents[i].rep);
					p += n; done = TRUE; break;
				}
			}
			if (!done && p[1] == '#') {
				gchar *semi = strchr(p, ';');
				if (semi && semi - p < 10) {
					gunichar ch = (p[2] == 'x' || p[2] == 'X') ?
						(gunichar) g_ascii_strtoull(p + 3, NULL, 16) :
						(gunichar) g_ascii_strtoull(p + 2, NULL, 10);
					if (ch) g_string_append_unichar(out, ch);
					p = semi + 1; done = TRUE;
				}
			}
			if (!done) g_string_append_c(out, *p++);
		} else {
			g_string_append_c(out, *p++);
		}
	}
	/* trim trailing newlines */
	while (out->len && out->str[out->len - 1] == '\n') g_string_truncate(out, out->len - 1);
	return g_string_free(out, FALSE);
}

gchar *sipe_backend_markup_strip_html(const gchar *html)
{
	return sfb_html_to_text(html);
}

gchar *sipe_backend_markup_css_property(const gchar *style, const gchar *option)
{
	/* style: "a: b; c: d" — return value of option */
	if (!style || !option) return NULL;
	gchar **decls = g_strsplit(style, ";", -1);
	gchar *result = NULL;
	for (gchar **d = decls; *d && !result; d++) {
		gchar **kv = g_strsplit(*d, ":", 2);
		if (kv[0] && kv[1] && g_ascii_strcasecmp(g_strstrip(kv[0]), option) == 0)
			result = g_strdup(g_strstrip(kv[1]));
		g_strfreev(kv);
	}
	g_strfreev(decls);
	return result;
}
