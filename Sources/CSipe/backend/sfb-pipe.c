/* See sfb-pipe.h. GPLv2+. */
#if defined(SFB_RDP) && !defined(SFB_PORTABLE)   /* there: gui/gstreamer/pipe.c */
#include "sfb-pipe.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "csipe.h"

#define MAX_PENDING (64u << 20)

struct sfb_pipe {
	guint id;
	int fd;
	sfb_pipe_output output;
	void *ctx;
	dispatch_queue_t queue;
	dispatch_source_t reader, writer;
	dispatch_group_t open;     /* left when both sources let the descriptor go */
	gboolean writing, held;    /* the writer runs, the reader does not */
	GByteArray *pending;       /* not taken by FreeRDP yet */
};

/* queue only */
static GHashTable *pipes;
static guint next_id = 1;

static void on_readable(struct sfb_pipe *p)
{
	guint id = p->id;
	guint8 buf[4096];
	for (;;) {
		ssize_t n = read(p->fd, buf, sizeof buf);
		if (n > 0) {
			gboolean more = p->output(p->ctx, buf, (gsize) n);
			/* the call may have ended in there */
			if (g_hash_table_lookup(pipes, GUINT_TO_POINTER(id)) != p) return;
			if (more) continue;
			if (!p->held) dispatch_suspend(p->reader);
			p->held = TRUE;
			return;
		}
		if (n < 0 && errno == EINTR) continue;
		if (n == 0 || errno != EAGAIN)
			dispatch_source_cancel(p->reader);   /* FreeRDP says why */
		return;
	}
}

static void flush(struct sfb_pipe *p)
{
	guint done = 0;
	while (done < p->pending->len) {
		ssize_t n = write(p->fd, p->pending->data + done, p->pending->len - done);
		if (n > 0) { done += (guint) n; continue; }
		if (n < 0 && errno == EINTR) continue;
		if (n < 0 && errno != EAGAIN) done = p->pending->len;   /* closed: nobody to read it */
		break;
	}
	if (done) g_byte_array_remove_range(p->pending, 0, done);

	gboolean want = p->pending->len > 0;
	if (want == p->writing) return;
	p->writing = want;
	if (want) dispatch_resume(p->writer);
	else dispatch_suspend(p->writer);
}

struct sfb_pipe *sfb_pipe_open(dispatch_queue_t queue, int buffer, sfb_pipe_output output, void *ctx, int *peer)
{
	int fds[2];
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds)) return NULL;
	for (int i = 0; i < 2; i++) {
		int on = 1, in = 256 * 1024;
		setsockopt(fds[i], SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
		setsockopt(fds[i], SOL_SOCKET, SO_RCVBUF, i ? &in : &buffer, sizeof in);
		setsockopt(fds[i], SOL_SOCKET, SO_SNDBUF, i ? &buffer : &in, sizeof in);
		fcntl(fds[i], F_SETFD, FD_CLOEXEC);
		fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL) | O_NONBLOCK);
	}
	*peer = fds[1];

	struct sfb_pipe *p = g_new0(struct sfb_pipe, 1);
	p->id = next_id++;
	p->fd = fds[0];
	p->queue = queue;
	p->output = output;
	p->ctx = ctx;
	p->pending = g_byte_array_new();
	if (!pipes) pipes = g_hash_table_new(NULL, NULL);
	g_hash_table_insert(pipes, GUINT_TO_POINTER(p->id), p);

	p->reader = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t) p->fd, 0, queue);
	p->writer = dispatch_source_create(DISPATCH_SOURCE_TYPE_WRITE, (uintptr_t) p->fd, 0, queue);
	dispatch_source_set_event_handler(p->reader, ^{ on_readable(p); });
	dispatch_source_set_event_handler(p->writer, ^{ flush(p); });
	dispatch_group_t open = p->open = dispatch_group_create();
	dispatch_group_enter(open);
	dispatch_group_enter(open);
	dispatch_source_set_cancel_handler(p->reader, ^{ dispatch_group_leave(open); });
	dispatch_source_set_cancel_handler(p->writer, ^{ dispatch_group_leave(open); });
	dispatch_resume(p->reader);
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
	if (!p->held) return;
	p->held = FALSE;
	dispatch_resume(p->reader);
}

void sfb_pipe_shutdown(struct sfb_pipe *p)
{
	shutdown(p->fd, SHUT_RDWR);
}

void sfb_pipe_close_peer(int fd) { close(fd); }

void sfb_pipe_close(struct sfb_pipe *p)
{
	g_hash_table_remove(pipes, GUINT_TO_POINTER(p->id));
	sfb_pipe_shutdown(p);
	/* no event may come any more: this is on their queue */
	dispatch_source_cancel(p->reader);
	dispatch_source_cancel(p->writer);
	/* a suspended source must run to be released */
	if (p->held) dispatch_resume(p->reader);
	if (!p->writing) dispatch_resume(p->writer);
	int fd = p->fd;
	dispatch_group_notify(p->open, p->queue, ^{ close(fd); });
	dispatch_release(p->reader);
	dispatch_release(p->writer);
	dispatch_release(p->open);
	g_byte_array_unref(p->pending);
	g_free(p);
}
#endif /* SFB_RDP */
