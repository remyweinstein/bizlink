/* Where the password may go: the core with a network of its own, no sockets. GPLv2+.
 *
 * Everybody here asks for a password (HTTP 401, Basic). It may be given only to
 * servers of the user's own domain, and only over TLS. */
#include <string.h>
#include <time.h>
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

/* A server with the sign-in through a browser: `page` is what it names, `token` what it takes. */
static const gchar *page = NULL, *token = "good-token";
static guint refused;

static const gchar *signs_in(const Wire *w, const gchar *request)
{
	static gchar *text;
	const gchar *type = "text/xml", *status = "200 OK", *more = "";
	gchar *body = NULL, *bearer = g_strdup_printf("\r\nAuthorization: Bearer %s\r\n", token);
	if (!secure(w)) text = NULL;
	else if (strstr(request, " /WebTicket/Service.svc/mex ")) {
		gchar *named = page ? g_strdup_printf(" af:authorizationUri=\"%s\"", page) : g_strdup("");
		body = g_strdup_printf("<wsdl:definitions xmlns:wsdl=\"w\" xmlns:wsp=\"p\" xmlns:wsu=\"u\" xmlns:soap=\"s\" xmlns:af=\"a\">"
			"<wsp:Policy wsu:Id=\"OAuth_policy\"><wsp:ExactlyOne><wsp:All><af:OAuth%s/></wsp:All></wsp:ExactlyOne></wsp:Policy>"
			"<wsdl:service><wsdl:port name=\"WebTicketServiceWinNegotiate\"><soap:address location=\"https://%s:4443/WebTicket/Service.svc\"/></wsdl:port>"
			"<wsdl:port name=\"OAuth\"><soap:address location=\"https://%s:4443/WebTicket/Service.svc/OAuth\"/></wsdl:port></wsdl:service>"
			"</wsdl:definitions>", named, w->host, w->host);
		g_free(named);
	} else if (g_str_has_prefix(request, "POST /WebTicket/Service.svc/OAuth ")) {
		if (strstr(request, bearer))
			body = g_strdup("<Envelope><Body><Lifetime><Created>2026-01-01T00:00:00Z</Created><Expires>2099-01-01T00:00:00Z</Expires></Lifetime>"
				"<Assertion AssertionID=\"1\">the-ticket</Assertion></Body></Envelope>");
		else {
			refused++;
			status = "401 Unauthorized";
			more = "WWW-Authenticate: Bearer realm=\"x\"\r\nWWW-Authenticate: NTLM\r\n";
		}
	} else if (strstr(request, "X-MS-WebTicket: opaque=")) {
		type = "application/vnd.microsoft.rtc.autodiscover+xml; v=1";
		body = g_strdup("<AutodiscoverResponse AccessLocation=\"External\"><User>"
				"<SipClientExternalAccess fqdn=\"sip.example.org\" port=\"443\"/></User></AutodiscoverResponse>");
	} else if (g_str_has_prefix(w->host, "lyncdiscover")) {
		type = "application/vnd.microsoft.rtc.autodiscover+xml; v=1";
		body = g_strdup("<AutodiscoverResponse AccessLocation=\"External\"><Root>"
				"<Link token=\"User\" href=\"https://web.example.org/user\"/></Root></AutodiscoverResponse>");
	} else {
		status = "401 Unauthorized";
		more = "X-MS-WebTicketURL: https://web.example.org/WebTicket/Service.svc\r\n";
	}
	g_free(bearer);
	if (!secure(w)) return NULL;
	g_free(text);
	text = g_strdup_printf("HTTP/1.1 %s\r\n%sContent-Type: %s\r\nContent-Length: %u\r\n\r\n%s", status, more, type,
			       (guint) (body ? strlen(body) : 0), body ? body : "");
	g_free(body);
	return text;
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

static int auth = SFB_AUTH_NTLM;
static gchar *asked, *told;

static void event(void *ctx, const sfb_event *e)
{
	(void) ctx;
	if (e->kind == SFB_EV_LOG && g_getenv("DEBUG")) g_print("%s\n", e->a);
	if (e->kind == SFB_EV_SIGN_IN && !asked) asked = g_strdup_printf("%s %s", e->a, e->b);
	if (e->kind == SFB_EV_CONNECTION_ERROR && !told) told = g_strdup(e->a);
}

static struct sipe_core_private *start(const gchar *(*with)(const Wire *, const gchar *))
{
	const sfb_config config = {
		.signin = "test@example.org", .login = "EXAMPLE\\test",
		.password = auth == SFB_AUTH_BROWSER ? NULL : "local-test",
		.transport = SFB_TRANSPORT_TLS, .auth = auth, .debug = g_getenv("DEBUG") != NULL
	};
	if (client) sfb_client_free(client);
	wires = NULL; /* the old ones are left to the end of the process */
	answer = with;
	client = sfb_client_new(&config, event, NULL, NULL);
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

/* Server discovery with a token, or without one. */
static void browser(const gchar *with)
{
	g_clear_pointer(&asked, g_free);
	g_clear_pointer(&told, g_free);
	found = NULL;
	refused = 0;
	struct sipe_core_private *core = start(signs_in);
	if (with) sfb_client_set_token(client, "https://web.example.org/", with, time(NULL) + 3600);
	sipe_lync_autodiscover_start(core, lync_done, NULL);
	run();
}

static gboolean sent(const gchar *what)
{
	for (GList *l = wires; l; l = l->next)
		if (strstr(((Wire *) l->data)->sent->str, what)) return TRUE;
	return FALSE;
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

	auth = SFB_AUTH_BROWSER;
	page = "https://sts.example.org/adfs/oauth2/authorize";
	browser(NULL);
	check("sign-in through a browser: the page is asked for",
	      !g_strcmp0(asked, "https://sts.example.org/adfs/oauth2/authorize https://web.example.org/") && !sent("Authorization: "));
	browser("good-token");
	check("  a token becomes a web ticket", !asked && !told && !g_strcmp0(found, "sip.example.org"));
	browser("bad-token");
	check("  a refused token is not sent again, and it is told",
	      refused == 1 && !found && !g_strcmp0(told, "The server did not accept the browser sign-in"));
	check("  and nothing else is tried", !sent("Authorization: NTLM") && !sent("Authorization: Negotiate"));
	page = "http://sts.example.org/adfs/oauth2/authorize";
	browser("good-token");
	check("  a page without encryption is not opened", !asked && !sent("Bearer"));
	page = NULL;
	browser("good-token");
	check("  a server without it is told", !sent("Bearer") &&
	      !g_strcmp0(told, "The server does not offer sign-in through a browser"));

	sfb_client_free(client);
	return failures ? 1 : 0;
}
