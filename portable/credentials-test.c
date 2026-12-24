/* Where the password may go: the core with a network of its own, no sockets. GPLv2+.
 *
 * Everybody here asks for a password (HTTP 401, Basic). It may be given only to
 * servers of the user's own domain, and only over TLS. */
#include <string.h>
#include <glib.h>
#include "sfb-private.h"
#include "sipe-core-private.h"
#include "sipe-http.h"
#include "sipe-ews-autodiscover.h"
#include "sipe-lync-autodiscover.h"

void sfb_core_conf_join(struct sipe_core_public *sipe_public, const gchar *link, gboolean audio);
void sipe_buddy_update_photo(struct sipe_core_private *sipe_private, const gchar *uri,
	const gchar *photo_hash, const gchar *photo_url, const gchar *headers);

/* ---- the network: instead of portable/network.c -------------------- */

typedef struct {
	struct sipe_transport_connection conn; /* first */
	sipe_connect_setup setup;
	gchar *host;
	GString *sent;
	gsize seen;            /* of it already answered */
	gboolean told, closed;
} Wire;

static GList *wires;           /* every connection of a scenario, in order */
static gboolean twice;         /* every answer comes two times */
static const gchar *(*answer)(const Wire *w, const gchar *request);

struct sipe_transport_connection *sipe_backend_transport_connect(
	struct sipe_core_public *pub, const sipe_connect_setup *setup)
{
	(void) pub;
	Wire *w = g_new0(Wire, 1);
	w->setup = *setup;
	w->host = g_strdup(setup->server_name);
	w->setup.server_name = w->host;
	w->sent = g_string_new(NULL);
	w->conn.type = setup->type;
	w->conn.user_data = setup->user_data;
	wires = g_list_append(wires, w);
	return &w->conn;
}

void sipe_backend_transport_message(struct sipe_transport_connection *conn, const gchar *msg)
{
	g_string_append(((Wire *) conn)->sent, msg);
}

void sipe_backend_transport_flush(struct sipe_transport_connection *conn) { (void) conn; }
gchar *sipe_backend_transport_ip_address(struct sipe_transport_connection *conn)
{
	(void) conn;
	return g_strdup("127.0.0.1");
}
void sipe_backend_transport_disconnect(struct sipe_transport_connection *conn)
{
	if (conn) ((Wire *) conn)->closed = TRUE;
}
void sfb_transports_shutdown(sfb_client *c) { (void) c; }

static gboolean secure(const Wire *w) { return w->setup.type == SIPE_TRANSPORT_TLS; }
static gboolean own(const Wire *w)
{
	return !g_ascii_strcasecmp(w->host, "example.org") ||
	       g_str_has_suffix(w->host, ".example.org");
}

/* Lets everything run until nobody has anything to say. */
static void run(void)
{
	for (int quiet = 0, round = 0; quiet < 3 && round < 500; round++) {
		gboolean busy = FALSE;
		for (GList *l = wires; l; l = l->next) {
			Wire *w = l->data;
			if (w->closed) continue;
			if (!w->told) {
				w->told = busy = TRUE;
				w->setup.connected(&w->conn);
				continue;
			}
			if (w->sent->len == w->seen) continue;
			const gchar *request = w->sent->str + w->seen;
			w->seen = w->sent->len;
			busy = TRUE;
			const gchar *text = answer(w, request);
			if (!text) {
				w->setup.error(&w->conn, "refused by the test");
				continue;
			}
			g_free(w->conn.buffer);
			w->conn.buffer = g_strdup(text);
			w->conn.buffer_used = strlen(text);
			w->conn.buffer_length = w->conn.buffer_used + 1;
			w->setup.input(&w->conn);
			if (twice && !w->closed) {
				g_free(w->conn.buffer);
				w->conn.buffer = g_strdup(text);
				w->conn.buffer_used = strlen(text);
				w->conn.buffer_length = w->conn.buffer_used + 1;
				w->setup.input(&w->conn);
			}
		}
		while (g_main_context_iteration(NULL, FALSE)) ;
		quiet = busy ? 0 : quiet + 1;
	}
}

/* ---- answers -------------------------------------------------------- */

#define ASKS "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"x\"\r\nContent-Length: 0\r\n\r\n"

static const gchar *asks(const Wire *w, const gchar *request)
{
	(void) w; (void) request;
	return ASKS;
}

static const gchar *moved_to;

/* Exchange discovery: only plain HTTP answers, and sends the client elsewhere. */
static const gchar *moves(const Wire *w, const gchar *request)
{
	if (!g_ascii_strcasecmp(w->host, "autodiscover.example.org")) {
		static gchar *text;
		if (secure(w)) return NULL;
		if (!g_str_has_prefix(request, "GET ")) return ASKS;
		g_free(text);
		return text = g_strdup_printf("HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n", moved_to);
	}
	if (!g_ascii_strcasecmp(w->host, "example.org")) return NULL;
	return ASKS;
}

/* A server of ours sends on, with TLS, to an address without it. */
static const gchar *downgrades(const Wire *w, const gchar *request)
{
	(void) request;
	return secure(w) ? "HTTP/1.1 302 Found\r\nLocation: http://mail.example.org/plain\r\nContent-Length: 0\r\n\r\n" : ASKS;
}

/* Two answers to one request. */
static const gchar *repeats(const Wire *w, const gchar *request)
{
	(void) w; (void) request;
	return "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
}

static const gchar *user_link;
static gboolean gives_topology;

/* Lync discovery: only plain HTTP answers. */
static const gchar *discovers(const Wire *w, const gchar *request)
{
	static gchar *text;
	(void) request;
	if (g_str_has_prefix(w->host, "lyncdiscover")) {
		if (secure(w)) return NULL;
		gchar *body = gives_topology
			? g_strdup("<AutodiscoverResponse AccessLocation=\"External\"><User>"
				   "<SipClientExternalAccess fqdn=\"sip.evil.test\" port=\"443\"/></User></AutodiscoverResponse>")
			: g_strdup_printf("<AutodiscoverResponse AccessLocation=\"External\"><Root>"
					  "<Link token=\"User\" href=\"%s\"/></Root></AutodiscoverResponse>", user_link);
		g_free(text);
		text = g_strdup_printf("HTTP/1.1 200 OK\r\nContent-Type: application/vnd.microsoft.rtc.autodiscover+xml; v=1\r\n"
				       "Content-Length: %u\r\n\r\n%s", (guint) strlen(body), body);
		g_free(body);
		return text;
	}
	g_free(text);
	return text = g_strdup_printf("HTTP/1.1 401 Unauthorized\r\nX-MS-WebTicketURL: https://%s/WebTicket\r\n"
				      "Content-Length: 0\r\n\r\n", w->host);
}

/* ---- what came of it ------------------------------------------------ */

static int failures;

static void check(const gchar *name, gboolean good)
{
	g_print("%s %s\n", good ? "ok    " : "FAILED", name);
	if (!good) failures++;
}

/* Nobody else has got the password; `expected`: a server of ours has. */
static void finish(const gchar *name, gboolean expected)
{
	gboolean given = FALSE, leaked = FALSE;
	run();
	for (GList *l = wires; l; l = l->next) {
		Wire *w = l->data;
		if (!strstr(w->sent->str, "\r\nAuthorization: ") && !strstr(w->sent->str, "local-test")) continue;
		if (own(w) && secure(w)) given = TRUE;
		else {
			g_print("       the password went to %s, %s\n", w->host, secure(w) ? "TLS" : "no encryption");
			leaked = TRUE;
		}
	}
	check(name, !leaked && given == expected);
}

static gboolean reached(const gchar *host)
{
	for (GList *l = wires; l; l = l->next)
		if (!g_ascii_strcasecmp(((Wire *) l->data)->host, host)) return TRUE;
	return FALSE;
}

static sfb_client *client;

static struct sipe_core_private *start(const gchar *(*with)(const Wire *, const gchar *))
{
	const sfb_config config = {
		.signin = "test@example.org", .login = "EXAMPLE\\test", .password = "local-test",
		.transport = SFB_TRANSPORT_TLS, .auth = SFB_AUTH_NTLM
	};
	if (client) sfb_client_free(client);
	wires = NULL; /* the old ones are left to the end of the process */
	answer = with;
	client = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_nonnull(client);
	return (struct sipe_core_private *) client->public;
}

static void ews_done(struct sipe_core_private *c, const struct sipe_ews_autodiscover_data *d, gpointer p)
{
	(void) c; (void) d; (void) p;
}

static const gchar *found;
static void lync_done(struct sipe_core_private *c, GSList *servers, gpointer p)
{
	(void) c; (void) p;
	for (; servers; servers = sipe_lync_autodiscover_pop(servers)) {
		struct sipe_lync_autodiscover_data *d = servers->data;
		if (d) found = g_strdup(d->server);
	}
}

static void photo(const gchar *(*with)(const Wire *, const gchar *), const gchar *url)
{
	sipe_buddy_update_photo(start(with), "sip:anna@example.org", "hash", url, NULL);
}

int main(void)
{
	photo(asks, "https://evil.test/photo.jpg");
	finish("a photo elsewhere", FALSE);
	photo(asks, "https://notexample.org/photo.jpg");
	finish("a photo of a similar domain", FALSE);
	photo(asks, "http://photos.example.org/photo.jpg");
	finish("a photo without encryption", FALSE);
	photo(asks, "https://photos.example.org/photo.jpg");
	finish("a photo on our server", TRUE);
	photo(asks, "<ewsUrl>https://evil.test/EWS</ewsUrl><primarySMTP>anna@example.org</primarySMTP>");
	finish("a photo in somebody else's Exchange", FALSE);
	photo(asks, "<ewsUrl>https://mail.example.org/EWS</ewsUrl><primarySMTP>anna@example.org</primarySMTP>");
	finish("a photo in our Exchange", TRUE);
	photo(downgrades, "<ewsUrl>https://mail.example.org/EWS</ewsUrl><primarySMTP>anna@example.org</primarySMTP>");
	finish("a redirect that drops encryption", FALSE);

	/* the same address with and without TLS is not the same connection */
	struct sipe_core_private *core = start(asks);
	sipe_buddy_update_photo(core, "sip:anna@example.org", "1", "http://mail.example.org:443/a", NULL);
	run();
	sipe_buddy_update_photo(core, "sip:boris@example.org", "2", "https://mail.example.org:443/b", NULL);
	finish("TLS after a plain connection to the same port", TRUE);

	twice = TRUE;
	photo(repeats, "https://photos.example.org/photo.jpg");
	finish("an answer nobody asked for", FALSE);
	twice = FALSE;

	start(asks);
	sfb_core_conf_join(client->public, "https://evil.test/meet/owner/ABC", FALSE);
	finish("a link to a meeting elsewhere", FALSE);

	moved_to = "https://evil.test/Autodiscover.xml";
	sipe_ews_autodiscover_start(start(moves), ews_done, NULL);
	finish("Exchange discovery sent elsewhere", FALSE);
	moved_to = "http://mail.example.org/Autodiscover.xml";
	sipe_ews_autodiscover_start(start(moves), ews_done, NULL);
	finish("Exchange discovery without encryption", FALSE);
	moved_to = "https://mail.example.org/Autodiscover.xml";
	sipe_ews_autodiscover_start(start(moves), ews_done, NULL);
	finish("Exchange discovery sent to our server", TRUE);

	user_link = "https://web.evil.test/user";
	sipe_lync_autodiscover_start(start(discovers), lync_done, NULL);
	finish("server discovery sent elsewhere", FALSE);
	check("  and nobody was asked there", !reached("web.evil.test"));
	user_link = "https://web.example.org/user";
	sipe_lync_autodiscover_start(start(discovers), lync_done, NULL);
	run();
	check("server discovery sent to our server", reached("web.example.org"));
	gives_topology = TRUE;
	found = NULL;
	sipe_lync_autodiscover_start(start(discovers), lync_done, NULL);
	run();
	check("a SIP server named without encryption is not taken", !found);

	sfb_client_free(client);
	return failures ? 1 : 0;
}
