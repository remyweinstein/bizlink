/* See sfb-pipe.h. The same as sfb-pipe.c, on the GLib main context. GPLv2+. */
#include "sfb-pipe.h"

#include <gio/gio.h>
#ifdef G_OS_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "csipe.h"

#define MAX_PENDING (64u << 20)
#define ROUNDS 64   /* reads at once: the window lives on this context too */

struct sfb_pipe {
	guint id;
	GSocket *socket;
	sfb_pipe_output output;
	void *ctx;
	GSource *reader, *writer;  /* NULL while there is nothing to wait for */
	GByteArray *pending;       /* not taken by FreeRDP yet */
};

/* main context only */
static GHashTable *pipes;
static guint next_id = 1;

#ifdef G_OS_WIN32
/* Windows has no socketpair(): a connection to ourselves, over the loopback. */
static gboolean pair(int fds[2])
{
	struct sockaddr_in at = { .sin_family = AF_INET }, mine, came;
	int size = sizeof at, on = 1;
	const DWORD flags = WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT;
	SOCKET door = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, flags);
	SOCKET one = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, flags), two = INVALID_SOCKET;
	at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (door != INVALID_SOCKET && one != INVALID_SOCKET &&
	    !setsockopt(door, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *) &on, sizeof on) &&
	    !bind(door, (struct sockaddr *) &at, sizeof at) && !getsockname(door, (struct sockaddr *) &at, &size) &&
	    !listen(door, 1) && !connect(one, (struct sockaddr *) &at, sizeof at)) {
		size = sizeof mine;
		gboolean known = !getsockname(one, (struct sockaddr *) &mine, &size);
		/* another program may have come in first */
		for (int i = 0; known && i < 8 && two == INVALID_SOCKET; i++) {
			size = sizeof came;
			two = accept(door, (struct sockaddr *) &came, &size);
			if (two == INVALID_SOCKET) break;
			if (came.sin_port == mine.sin_port && came.sin_addr.s_addr == mine.sin_addr.s_addr) break;
			closesocket(two);
			two = INVALID_SOCKET;
		}
	}
	if (door != INVALID_SOCKET) closesocket(door);
	if (two == INVALID_SOCKET) {
		if (one != INVALID_SOCKET) closesocket(one);
		return FALSE;
	}
	SetHandleInformation((HANDLE) two, HANDLE_FLAG_INHERIT, 0);
	setsockopt(one, IPPROTO_TCP, TCP_NODELAY, (const char *) &on, sizeof on);
	setsockopt(two, IPPROTO_TCP, TCP_NODELAY, (const char *) &on, sizeof on);
	fds[0] = (int) one;   /* socket handles fit: FreeRDP and GLib keep them in an int too */
	fds[1] = (int) two;
	return TRUE;
}

void sfb_pipe_close_peer(int fd) { closesocket((SOCKET) fd); }
#else
static gboolean pair(int fds[2])
{
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds)) return FALSE;
	for (int i = 0; i < 2; i++) fcntl(fds[i], F_SETFD, FD_CLOEXEC);
	fcntl(fds[1], F_SETFL, fcntl(fds[1], F_GETFL) | O_NONBLOCK);
	return TRUE;
}

void sfb_pipe_close_peer(int fd) { close(fd); }
#endif

static void forget(GSource **source)
{
	if (!*source) return;
	g_source_destroy(*source);
	g_source_unref(*source);
	*source = NULL;
}

static void watch(struct sfb_pipe *p, GSource **source, GIOCondition when, GSocketSourceFunc ready)
{
	if (*source) return;
	*source = g_socket_create_source(p->socket, when, NULL);
	g_source_set_callback(*source, G_SOURCE_FUNC(ready), p, NULL);
	g_source_attach(*source, NULL);
}

static gboolean on_readable(GSocket *socket, GIOCondition condition, gpointer data)
{
	struct sfb_pipe *p = data;
	guint id = p->id;
	gchar buf[4096];
	(void) condition;
	for (int i = 0; i < ROUNDS; i++) {
		GError *error = NULL;
		gssize n = g_socket_receive(socket, buf, sizeof buf, NULL, &error);
		if (n > 0) {
			gboolean more = p->output(p->ctx, (const guint8 *) buf, (gsize) n);
			/* the call may have ended in there */
			if (g_hash_table_lookup(pipes, GUINT_TO_POINTER(id)) != p) return G_SOURCE_REMOVE;
			if (more) continue;
			forget(&p->reader);
			return G_SOURCE_REMOVE;
		}
		gboolean later = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK);
		g_clear_error(&error);
		if (later) return G_SOURCE_CONTINUE;
		forget(&p->reader);   /* closed: FreeRDP says why */
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static void flush(struct sfb_pipe *p);

static gboolean on_writable(GSocket *socket, GIOCondition condition, gpointer data)
{
	(void) socket; (void) condition;
	flush(data);
	return ((struct sfb_pipe *) data)->writer ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void flush(struct sfb_pipe *p)
{
	guint done = 0;
	while (done < p->pending->len) {
		GError *error = NULL;
		gssize n = g_socket_send(p->socket, (const gchar *) p->pending->data + done, p->pending->len - done,
					 NULL, &error);
		if (n > 0) { done += (guint) n; continue; }
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
			done = p->pending->len;   /* closed: nobody to read it */
		g_clear_error(&error);
		break;
	}
	if (done) g_byte_array_remove_range(p->pending, 0, done);
	if (p->pending->len) watch(p, &p->writer, G_IO_OUT, on_writable);
	else forget(&p->writer);
}

struct sfb_pipe *sfb_pipe_open(dispatch_queue_t queue, int buffer, sfb_pipe_output output, void *ctx, int *peer)
{
	int fds[2];
	(void) queue;
	if (!pair(fds)) return NULL;
	for (int i = 0; i < 2; i++) {
		int in = 256 * 1024;
		setsockopt(fds[i], SOL_SOCKET, SO_RCVBUF, (const void *) (i ? &in : &buffer), sizeof in);
		setsockopt(fds[i], SOL_SOCKET, SO_SNDBUF, (const void *) (i ? &buffer : &in), sizeof in);
	}
	GError *error = NULL;
	GSocket *ours = g_socket_new_from_fd(fds[0], &error);
	if (!ours) {
		sfb_log(error->message);
		g_error_free(error);
		sfb_pipe_close_peer(fds[0]);
		sfb_pipe_close_peer(fds[1]);
		return NULL;
	}
	g_socket_set_blocking(ours, FALSE);
	*peer = fds[1];

	struct sfb_pipe *p = g_new0(struct sfb_pipe, 1);
	p->id = next_id++;
	p->socket = ours;
	p->output = output;
	p->ctx = ctx;
	p->pending = g_byte_array_new();
	if (!pipes) pipes = g_hash_table_new(NULL, NULL);
	g_hash_table_insert(pipes, GUINT_TO_POINTER(p->id), p);
	watch(p, &p->reader, G_IO_IN, on_readable);
	return p;
}

void sfb_pipe_write(struct sfb_pipe *p, const guint8 *data, gsize len)
{
	if (len > MAX_PENDING - MIN(p->pending->len, MAX_PENDING)) {
		sfb_log("rdp: too much unread data, closing");
		sfb_pipe_shutdown(p);
		g_byte_array_set_size(p->pending, 0);
		return;
	}
	g_byte_array_append(p->pending, data, (guint) len);
	flush(p);
}

void sfb_pipe_resume(struct sfb_pipe *p)
{
	watch(p, &p->reader, G_IO_IN, on_readable);
}

void sfb_pipe_shutdown(struct sfb_pipe *p)
{
	g_socket_shutdown(p->socket, TRUE, TRUE, NULL);
}

void sfb_pipe_close(struct sfb_pipe *p)
{
	g_hash_table_remove(pipes, GUINT_TO_POINTER(p->id));
	sfb_pipe_shutdown(p);
	forget(&p->reader);
	forget(&p->writer);
	g_socket_close(p->socket, NULL);
	g_object_unref(p->socket);
	g_byte_array_unref(p->pending);
	g_free(p);
}
