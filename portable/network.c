/* GIO transport for the single-threaded SIPE client. GPLv2+. */
#include "sfb-private.h"
#include <gio/gio.h>
#include <string.h>
#include <gio/gnetworking.h> /* IPPROTO_TCP and TCP_KEEP* on each platform */

typedef struct {
	struct sipe_transport_connection conn; /* first, for SIPE callbacks */
	sfb_client *client;
	sipe_connect_setup setup;
	GSocketConnection *socket;
	GCancellable *cancel;
	GQueue messages;
	gchar *ip;
	guint refs;
	guint timeout;         /* until connected */
	gboolean failed;
} Transport;

/* The client and each pending operation own one reference. SIPE can
 * disconnect from inside any callback, including input and error. */
static Transport *retain(Transport *t)
{
	t->refs++;
	return t;
}

static void release(Transport *t)
{
	if (--t->refs) return;
	g_queue_clear_full(&t->messages, g_free);
	g_clear_object(&t->socket);
	g_object_unref(t->cancel);
	g_free(t->conn.buffer);
	g_free(t->ip);
	g_free(t);
}

static gboolean active(Transport *t)
{
	return t->client && t->client->valid && !t->failed;
}

static void stop_waiting(Transport *t)
{
	if (t->timeout) g_source_remove(t->timeout);
	t->timeout = 0;
}

static void fail(Transport *t, GError *error)
{
	stop_waiting(t);
	if (active(t)) {
		t->failed = TRUE;
		t->setup.error(&t->conn, error ? error->message : "Server disconnected");
	}
	g_clear_error(&error);
}

/* A dead connection must be noticed within about a minute, not when TCP gives
 * up many minutes later: the server shows the user offline meanwhile. */
static void keep_alive(GSocketConnection *connection)
{
	GSocket *socket = g_socket_connection_get_socket(connection);
	if (!socket) return;
	g_socket_set_keepalive(socket, TRUE);
#ifdef TCP_KEEPIDLE
	g_socket_set_option(socket, IPPROTO_TCP, TCP_KEEPIDLE, 20, NULL);
#endif
#ifdef TCP_KEEPINTVL
	g_socket_set_option(socket, IPPROTO_TCP, TCP_KEEPINTVL, 10, NULL);
#endif
#ifdef TCP_KEEPCNT
	g_socket_set_option(socket, IPPROTO_TCP, TCP_KEEPCNT, 3, NULL);
#endif
#ifdef TCP_USER_TIMEOUT
	/* data sent but not acknowledged */
	g_socket_set_option(socket, IPPROTO_TCP, TCP_USER_TIMEOUT, 45000, NULL);
#endif
}

static void read_next(Transport *t);

static void received(GObject *source, GAsyncResult *result, gpointer data)
{
	Transport *t = data;
	GError *error = NULL;
	gssize n = g_input_stream_read_finish(G_INPUT_STREAM(source), result, &error);
	if (n <= 0) {
		fail(t, error);
	} else if (active(t)) {
		t->conn.buffer_used += n;
		t->conn.buffer[t->conn.buffer_used] = 0;
		t->setup.input(&t->conn);
		if (active(t)) read_next(t);
	}
	release(t);
}

static void read_next(Transport *t)
{
	struct sipe_transport_connection *c = &t->conn;
	if (c->buffer_length <= c->buffer_used + 1) {
		c->buffer_length = c->buffer_used + 16385;
		c->buffer = g_realloc(c->buffer, c->buffer_length);
	}
	g_input_stream_read_async(g_io_stream_get_input_stream(G_IO_STREAM(t->socket)),
		c->buffer + c->buffer_used, c->buffer_length - c->buffer_used - 1,
		G_PRIORITY_DEFAULT, t->cancel, received, retain(t));
}

static void write_next(Transport *t);

static void written(GObject *source, GAsyncResult *result, gpointer data)
{
	Transport *t = data;
	GError *error = NULL;
	g_free(g_queue_pop_head(&t->messages));
	if (!g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result, NULL, &error))
		fail(t, error);
	else if (active(t) && t->messages.head)
		write_next(t);
	release(t);
}

static void write_next(Transport *t)
{
	const gchar *msg = g_queue_peek_head(&t->messages);
	g_output_stream_write_all_async(g_io_stream_get_output_stream(G_IO_STREAM(t->socket)),
		msg, strlen(msg), G_PRIORITY_DEFAULT, t->cancel, written, retain(t));
}

/* Without it a silent address holds the sign-in for minutes. */
static gboolean too_long(gpointer data)
{
	Transport *t = data;
	t->timeout = 0;
	retain(t);
	g_cancellable_cancel(t->cancel);
	fail(t, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "The server does not answer"));
	release(t);
	return G_SOURCE_REMOVE;
}

static void connected(GObject *source, GAsyncResult *result, gpointer data)
{
	Transport *t = data;
	GError *error = NULL;
	t->socket = g_socket_client_connect_to_host_finish(G_SOCKET_CLIENT(source), result, &error);
	if (!t->socket) {
		fail(t, error);
	} else if (active(t)) {
		stop_waiting(t);
		keep_alive(t->socket);
		GSocketAddress *addr = g_socket_connection_get_local_address(t->socket, NULL);
		if (G_IS_INET_SOCKET_ADDRESS(addr)) {
			GInetSocketAddress *local = G_INET_SOCKET_ADDRESS(addr);
			t->ip = g_inet_address_to_string(g_inet_socket_address_get_address(local));
			t->conn.client_port = g_inet_socket_address_get_port(local);
		}
		g_clear_object(&addr);
		t->setup.connected(&t->conn);
		if (active(t)) read_next(t);
	}
	release(t);
}

struct sipe_transport_connection *sipe_backend_transport_connect(
	struct sipe_core_public *pub, const sipe_connect_setup *setup)
{
	if (setup->type != SIPE_TRANSPORT_TCP && setup->type != SIPE_TRANSPORT_TLS)
		return NULL;
	Transport *t = g_new0(Transport, 1);
	t->refs = 1;
	t->client = sfb_client_of(pub);
	t->client->transports = g_list_prepend(t->client->transports, t);
	t->cancel = g_cancellable_new();
	t->setup = *setup;
	t->conn.type = setup->type;
	t->conn.user_data = setup->user_data;
	GSocketClient *client = g_socket_client_new();
	g_socket_client_set_enable_proxy(client, FALSE);
	g_socket_client_set_tls(client, setup->type == SIPE_TRANSPORT_TLS);
	g_socket_client_connect_to_host_async(client, setup->server_name, setup->server_port,
		t->cancel, connected, retain(t));
	g_object_unref(client);
	t->timeout = g_timeout_add_seconds(sfb_connect_timeout(t->client), too_long, t);
	return &t->conn;
}

void sipe_backend_transport_message(struct sipe_transport_connection *conn, const gchar *msg)
{
	Transport *t = (Transport *)conn;
	if (!active(t) || !t->socket) return;
	g_queue_push_tail(&t->messages, g_strdup(msg));
	if (t->messages.length == 1) write_next(t);
}

void sipe_backend_transport_flush(struct sipe_transport_connection *conn)
{
	/* Writes already start immediately. */
}

gchar *sipe_backend_transport_ip_address(struct sipe_transport_connection *conn)
{
	Transport *t = (Transport *)conn;
	return g_strdup(t && t->ip ? t->ip : "0.0.0.0");
}

void sipe_backend_transport_disconnect(struct sipe_transport_connection *conn)
{
	Transport *t = (Transport *)conn;
	if (!t || !t->client) return;
	stop_waiting(t);
	t->client->transports = g_list_remove(t->client->transports, t);
	t->client = NULL;
	g_cancellable_cancel(t->cancel);
	release(t);
}

void sfb_transports_shutdown(sfb_client *c)
{
	while (c->transports)
		sipe_backend_transport_disconnect(c->transports->data);
}
