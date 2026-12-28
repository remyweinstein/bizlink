/* A server that takes the connection and never speaks must not hold the sign-in. GPLv2+. */
#include <gio/gio.h>
#include "sfb-private.h"

static GMainLoop *loop;
static gchar *told;

static void connected(struct sipe_transport_connection *c) { (void) c; g_assert_not_reached(); }
static void input(struct sipe_transport_connection *c) { (void) c; g_assert_not_reached(); }
static void error(struct sipe_transport_connection *c, const gchar *msg)
{
	told = g_strdup(msg);
	sipe_backend_transport_disconnect(c);   /* as the core does */
	g_main_loop_quit(loop);
}
static gboolean late(gpointer data) { (void) data; g_assert_not_reached(); return FALSE; }

int main(void)
{
	sfb_config config = { .signin = "test@example.org", .password = "x",
		.transport = SFB_TRANSPORT_TLS, .auth = SFB_AUTH_NTLM };
	sfb_client *client = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_nonnull(client);
	g_assert_cmpuint(sfb_connect_timeout(client), ==, SFB_SEARCH_TIMEOUT_SEC);
	client->connected = TRUE;
	g_assert_cmpuint(sfb_connect_timeout(client), ==, SFB_CONNECT_TIMEOUT_SEC);
	client->connected = FALSE;
	config.server = "sip.example.org"; config.port = "5061";
	sfb_client *manual = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_cmpuint(sfb_connect_timeout(manual), ==, SFB_CONNECT_TIMEOUT_SEC);
	sfb_client_free(manual);
	if (!g_tls_backend_supports_tls(g_tls_backend_get_default())) {
		g_print("no TLS module of GIO: skipped\n");
		return 77;
	}

	GSocketListener *listener = g_socket_listener_new();
	guint port = g_socket_listener_add_any_inet_port(listener, NULL, NULL);
	g_assert_cmpuint(port, >, 0);
	sipe_connect_setup setup = { SIPE_TRANSPORT_TLS, "127.0.0.1", port, client->public, connected, input, error };
	loop = g_main_loop_new(NULL, FALSE);

	/* given up by the core before the time is over: nothing comes later */
	sipe_backend_transport_disconnect(sipe_backend_transport_connect(client->public, &setup));

	guint guard = g_timeout_add_seconds(12, late, NULL);
	sipe_backend_transport_connect(client->public, &setup);
	g_main_loop_run(loop);
	g_source_remove(guard);
	g_assert_cmpstr(told, ==, "The server does not answer");
	while (g_main_context_iteration(NULL, FALSE)) ;
	g_print("ok: %s\n", told);
	g_object_unref(listener);
	sfb_client_free(client);
	return 0;
}
