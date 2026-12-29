/*
 * File transfer backend (Lync 2013+ / SfB: over the media data channel).
 *
 * The core (sipe-ft-lync.c) hands us one end of a pipe:
 *   incoming - we read file bytes from it and write them to disk,
 *   outgoing - we read the file and write it into the pipe; the core reads
 *              the other end through sipe_backend_fd_watch() and sends it.
 * Everything runs on sfb_queue; pipe I/O uses dispatch sources.
 *
 * GPLv2+.
 */
#include "sfb-private.h"
#include "sfb-media.h"

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#ifndef SFB_QT_MEDIA
#include <sys/ioctl.h>
#define channel_read read
#define channel_write write
#define channel_close close
#endif
#ifdef _WIN32
#define SFB_FILE_FLAGS (_O_BINARY | _O_NOINHERIT)
#else
#define SFB_FILE_FLAGS O_CLOEXEC
#endif
#include <sys/stat.h>
#include <unistd.h>

struct sipe_backend_fd {
	int fd;
};

/* used by the patched sipe-ft-lync.c */
guint sipe_backend_fd_watch(int fd, GIOFunc func, gpointer data);
void sipe_backend_fd_watch_remove(guint id);

struct sipe_backend_file_transfer {
	sfb_client *client;
	struct sipe_file_transfer *ft;   /* NULL once the core freed it */
	gboolean incoming;
	gchar *who;
	gchar *name;                     /* display name */
	gchar *path;                     /* local file */
	gsize size;
	gsize done;
	int file_fd;
	int pipe_fd;
	dispatch_source_t src;
	gboolean started, finished, ended_ft;
	/* outgoing: the whole file went into the connection; it is "sent" only
	 * once the receiver confirms it has every byte */
	gboolean drained;
	gint64 t_start, t_drained;
	guint8 pending[65536];           /* outgoing: read from file, not yet in pipe */
	gsize pending_len, pending_pos;
	gint64 last_progress;
	gchar *error;
};

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static void ft_emit(struct sipe_backend_file_transfer *x, sfb_ft_state state,
		    const gchar *err, gint64 n2)
{
	sfb_emit(x->client, SFB_EV_FT, x->who, x->name, x->path, err, state, n2, x);
}

static gboolean xfer_alive(sfb_client *c, struct sipe_backend_file_transfer *x)
{
	return c && x && g_list_find(c->xfers, x) != NULL;
}

static void io_close(struct sipe_backend_file_transfer *x)
{
	if (x->src) {
		dispatch_source_cancel(x->src);   /* cancel handler closes pipe_fd */
		dispatch_release(x->src);
		x->src = NULL;
	} else if (x->pipe_fd >= 0) {
		channel_close(x->pipe_fd);
	}
	x->pipe_fd = -1;
	if (x->file_fd >= 0) close(x->file_fd);
	x->file_fd = -1;
}

/* terminal state: failed or cancelled (done is handled separately) */
static void ft_stop(struct sipe_backend_file_transfer *x, sfb_ft_state state, const gchar *why)
{
	if (x->finished) return;
	x->finished = TRUE;
	io_close(x);
	if (x->incoming && x->path && x->done < x->size)
		g_unlink(x->path);                  /* no half files */
	g_free(x->error);
	x->error = g_strdup(why);
	ft_emit(x, state, why, (gint64) x->done);
}

static void progress(struct sipe_backend_file_transfer *x)
{
	gint64 now = g_get_monotonic_time();
	if (now - x->last_progress < 200000 && x->done < x->size) return;
	x->last_progress = now;
	ft_emit(x, SFB_FT_PROGRESS, NULL, (gint64) x->done);
}

static struct sipe_backend_file_transfer *xfer_new(struct sipe_core_public *pub,
						   struct sipe_file_transfer *ft,
						   gboolean incoming, const gchar *who)
{
	struct sipe_backend_file_transfer *x = g_new0(struct sipe_backend_file_transfer, 1);
	x->client = sfb_client_of(pub);
	x->ft = ft;
	x->incoming = incoming;
	x->who = g_strdup(who);
	x->file_fd = -1;
	x->pipe_fd = -1;
	ft->backend_private = x;
	x->client->xfers = g_list_append(x->client->xfers, x);
	return x;
}

/* ------------------------------------------------------------------ */
/* core -> backend                                                     */
/* ------------------------------------------------------------------ */

void sipe_backend_ft_incoming(struct sipe_core_public *sipe_public,
			      struct sipe_file_transfer *ft,
			      const gchar *who, const gchar *file_name, gsize file_size)
{
	struct sipe_backend_file_transfer *x = xfer_new(sipe_public, ft, TRUE, who);
	/* never trust a remote file name as a path */
	x->name = g_path_get_basename(file_name && *file_name ? file_name : "file");
	if (!*x->name || g_str_equal(x->name, ".") || g_str_equal(x->name, "..") ||
	    g_str_equal(x->name, G_DIR_SEPARATOR_S)) {
		g_free(x->name);
		x->name = g_strdup("file");
	}
	x->size = file_size;
	SIPE_DEBUG_INFO("ft: incoming '%s' (%" G_GSIZE_FORMAT " bytes)", x->name, x->size);
	ft_emit(x, SFB_FT_OFFER, NULL, (gint64) x->size);
}

void sipe_backend_ft_outgoing(struct sipe_core_public *sipe_public,
			      struct sipe_file_transfer *ft,
			      const gchar *who, const gchar *file_name)
{
	struct sipe_backend_file_transfer *x = xfer_new(sipe_public, ft, FALSE, who);
	struct stat st;

	x->path = g_strdup(file_name);
	x->name = g_path_get_basename(file_name);
	x->file_fd = g_open(file_name, O_RDONLY | SFB_FILE_FLAGS, 0);
	if (x->file_fd < 0 || fstat(x->file_fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		ft_stop(x, SFB_FT_FAILED, "Could not open the file");
		return;   /* the core transfer is not attached to anything yet */
	}
	x->size = (gsize) st.st_size;
	SIPE_DEBUG_INFO("ft: sending '%s' (%" G_GSIZE_FORMAT " bytes)", x->name, x->size);
	ft_emit(x, SFB_FT_SENDING, NULL, (gint64) x->size);

	sfb_client *c = x->client;
	if (ft->ft_init)
		ft->ft_init(ft, x->name, x->size, who);   /* -> media call + INVITE */
	(void) c;
}

/* incoming: pipe -> file */
static void on_pipe_readable(struct sipe_backend_file_transfer *x)
{
	guint8 buf[65536];
	sfb_client *c = x->client;
	struct sipe_file_transfer *ft = x->ft;

	for (;;) {
		ssize_t n = channel_read(x->pipe_fd, buf, sizeof buf);
		if (n > 0) {
			ssize_t off = 0;
			while (off < n) {
				ssize_t w = write(x->file_fd, buf + off, (size_t) (n - off));
				if (w < 0) {
					if (errno == EINTR) continue;
					ft_stop(x, SFB_FT_FAILED, "Could not write the file to disk");
					if (ft) sfb_media_ft_hangup(c, ft);
					return;
				}
				off += w;
			}
			x->done += (gsize) n;
			if (x->done >= x->size) break;
			continue;
		}
		if (n < 0 && errno == EINTR) continue;
		break;   /* EAGAIN or EOF */
	}

	if (x->done >= x->size) {
		x->finished = TRUE;
		io_close(x);
		SIPE_DEBUG_INFO("ft: received '%s' completely", x->name);
		ft_emit(x, SFB_FT_PROGRESS, NULL, (gint64) x->done);
		ft_emit(x, SFB_FT_DONE, NULL, (gint64) x->done);
		if (ft && ft->ft_end && !x->ended_ft) {
			x->ended_ft = TRUE;
			ft->ft_end(ft);           /* confirm to the sender */
		}
		return;
	}
	progress(x);
	/* pipe has room again: let the core move more bytes into it */
	if (ft) sfb_media_ft_pump(c, ft);
}

/* outgoing: file -> pipe */
static void on_pipe_writable(struct sipe_backend_file_transfer *x)
{
	for (;;) {
		if (x->pending_pos == x->pending_len) {
			ssize_t n = read(x->file_fd, x->pending, sizeof x->pending);
			if (n < 0 && errno == EINTR) continue;
			if (n < 0) {
				struct sipe_file_transfer *ft = x->ft;
				ft_stop(x, SFB_FT_FAILED, "Could not read the file");
				if (ft) sfb_media_ft_hangup(x->client, ft);
				return;
			}
			if (n == 0) {
				/* EOF: closing our end makes the core send END_OF_STREAM.
				 * Not done yet: libnice may still hold much of it in its
				 * queue; done is when the receiver confirms. */
				x->drained = TRUE;
				x->t_drained = g_get_monotonic_time();
				io_close(x);
				SIPE_DEBUG_INFO("ft: '%s' handed to the connection in %.1f s, waiting for the receiver",
						x->name, (x->t_drained - x->t_start) / 1e6);
				ft_emit(x, SFB_FT_PROGRESS, NULL, (gint64) x->done);
				return;
			}
			x->pending_len = (gsize) n;
			x->pending_pos = 0;
		}
		ssize_t w = channel_write(x->pipe_fd, x->pending + x->pending_pos,
				  x->pending_len - x->pending_pos);
		if (w < 0) {
			if (errno == EINTR) continue;
			if (errno != EAGAIN) {
				struct sipe_file_transfer *ft = x->ft;
				ft_stop(x, SFB_FT_FAILED, "The transfer channel is closed");
				if (ft) sfb_media_ft_hangup(x->client, ft);
			}
			break;
		}
		x->pending_pos += (gsize) w;
		x->done += (gsize) w;
	}
	progress(x);
}

void sipe_backend_ft_start(struct sipe_file_transfer *ft, struct sipe_backend_fd *fd,
			   const char *ip, unsigned port)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	(void) ip; (void) port;

	if (!x || !fd || fd->fd < 0) return;
	if (x->finished) { channel_close(fd->fd); return; }

	x->pipe_fd = fd->fd;   /* ours to close */
	x->t_start = g_get_monotonic_time();
#ifndef SFB_QT_MEDIA
	fcntl(x->pipe_fd, F_SETFL, fcntl(x->pipe_fd, F_GETFL) | O_NONBLOCK);
#endif
	x->started = TRUE;

	if (x->incoming && x->file_fd < 0) {
		ft_stop(x, SFB_FT_FAILED, "No file is chosen to save to");
		return;
	}

	int pfd = x->pipe_fd;
	x->src = dispatch_source_create(x->incoming ? DISPATCH_SOURCE_TYPE_READ
						    : DISPATCH_SOURCE_TYPE_WRITE,
					(uintptr_t) pfd, 0, sfb_queue());
	sfb_client *c = x->client;
	dispatch_source_set_event_handler(x->src, ^{
		if (!xfer_alive(c, x) || x->finished) return;
		if (x->incoming) on_pipe_readable(x); else on_pipe_writable(x);
	});
	dispatch_source_set_cancel_handler(x->src, ^{ channel_close(pfd); });
	dispatch_resume(x->src);
	ft_emit(x, SFB_FT_PROGRESS, NULL, 0);
}

void sipe_backend_ft_error(struct sipe_file_transfer *ft, const gchar *errmsg)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	SIPE_DEBUG_ERROR("ft error: %s", errmsg);
	if (x) {
		g_free(x->error);
		x->error = g_strdup(errmsg);
	}
}

const gchar *sipe_backend_ft_get_error(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	return x && x->error ? x->error : "error";
}

void sipe_backend_ft_cancel_local(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	if (!x || x->finished) return;
	gchar *why = g_strdup(x->error ? x->error : "The transfer was interrupted");
	ft_stop(x, SFB_FT_FAILED, why);
	g_free(why);

	/* the core calls this from deep inside its own handlers: end later */
	sfb_client *c = x->client;
	dispatch_async(sfb_queue(), ^{
		if (!xfer_alive(c, x) || !x->ft) return;
		struct sipe_file_transfer *f = x->ft;
		if (x->incoming && f->ft_cancelled) f->ft_cancelled(f);
		else sfb_media_ft_hangup(c, f);
	});
}

void sipe_backend_ft_cancel_remote(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	if (x) ft_stop(x, SFB_FT_CANCELLED, !x->incoming && !x->started ? "The other person declined the file"
							     : "The other person cancelled the transfer");
}

void sipe_backend_ft_set_completed(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	if (!x || x->finished) return;
	if (x->t_start) {
		double sec = (g_get_monotonic_time() - x->t_start) / 1e6;
		SIPE_DEBUG_INFO("ft: '%s' confirmed by the receiver: %zu bytes in %.1f s (%.0f KB/s)",
				x->name, x->done, sec, sec > 0 ? x->done / 1024.0 / sec : 0);
	}
	x->finished = TRUE;
	io_close(x);
	ft_emit(x, SFB_FT_DONE, NULL, (gint64) x->done);
}

void sipe_backend_ft_deallocate(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	if (!x) return;
	ft->backend_private = NULL;
	x->ft = NULL;

	if (!x->finished && x->t_start)
		SIPE_DEBUG_INFO("ft: '%s' ended unconfirmed after %.1f s (%zu of %zu bytes into the connection%s)",
				x->name, (g_get_monotonic_time() - x->t_start) / 1e6, x->done, x->size,
				x->drained ? ", all of it" : "");
	if (!x->finished) {
		gchar *why = g_strdup(x->error ? x->error : x->started || !x->incoming ? "The connection was lost"
										     : "The offer was withdrawn");
		ft_stop(x, x->incoming && !x->started && !x->path ? SFB_FT_CANCELLED : SFB_FT_FAILED, why);
		g_free(why);
	}
	io_close(x);
	x->client->xfers = g_list_remove(x->client->xfers, x);
	ft_emit(x, SFB_FT_GONE, NULL, (gint64) x->done);
	g_free(x->who);
	g_free(x->name);
	g_free(x->path);
	g_free(x->error);
	g_free(x);
}

/* legacy TFTP data path (OCS 2007 / Lync 2010) is not supported */
gssize sipe_backend_ft_read(SIPE_UNUSED_PARAMETER struct sipe_file_transfer *ft,
			    SIPE_UNUSED_PARAMETER guchar *data, SIPE_UNUSED_PARAMETER gsize size)
{
	return -1;
}

gssize sipe_backend_ft_write(SIPE_UNUSED_PARAMETER struct sipe_file_transfer *ft,
			     SIPE_UNUSED_PARAMETER const guchar *data, SIPE_UNUSED_PARAMETER gsize size)
{
	return -1;
}

gboolean sipe_backend_ft_is_incoming(struct sipe_file_transfer *ft)
{
	struct sipe_backend_file_transfer *x = ft->backend_private;
	return x && x->incoming;
}

/* ------------------------------------------------------------------ */
/* fds                                                                 */
/* ------------------------------------------------------------------ */

struct sipe_backend_fd *sipe_backend_fd_from_int(int fd)
{
	struct sipe_backend_fd *f = g_new0(struct sipe_backend_fd, 1);
	f->fd = fd;
	return f;
}

gboolean sipe_backend_fd_is_valid(struct sipe_backend_fd *fd)
{
	return fd && fd->fd >= 0;
}

void sipe_backend_fd_free(struct sipe_backend_fd *fd)
{
	g_free(fd);   /* the descriptor itself is owned elsewhere */
}

/* g_io_add_watch replacement for sipe-ft-lync.c (see vendor/README.vendor) */
struct fd_watch {
	guint id;
	GIOFunc func;
	gpointer data;
	dispatch_source_t src;
	gboolean suspended;
};

static GHashTable *fd_watches;   /* id -> struct fd_watch*, sfb_queue only */
static guint next_watch_id = 1;

static int bytes_available(int fd)
{
#ifdef SFB_QT_MEDIA
    return channel_available(fd);
#else
    int n = 0;
    return ioctl(fd, FIONREAD, &n) == 0 ? n : -1;
#endif
}

guint sipe_backend_fd_watch(int fd, GIOFunc func, gpointer data)
{
	if (!fd_watches) fd_watches = g_hash_table_new(g_direct_hash, g_direct_equal);

	struct fd_watch *w = g_new0(struct fd_watch, 1);
	w->id = next_watch_id++;
	w->func = func;
	w->data = data;
	w->src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t) fd, 0, sfb_queue());
	g_hash_table_insert(fd_watches, GUINT_TO_POINTER(w->id), w);

	guint id = w->id;
	dispatch_source_t src = w->src;
	dispatch_source_set_event_handler(src, ^{
		struct fd_watch *cur = g_hash_table_lookup(fd_watches, GUINT_TO_POINTER(id));
		if (!cur) return;
		int before = bytes_available(fd);
		gboolean again = cur->func(NULL, G_IO_IN, cur->data);
		cur = g_hash_table_lookup(fd_watches, GUINT_TO_POINTER(id));
		if (!cur) return;                   /* removed inside the callback */
		if (!again) { sipe_backend_fd_watch_remove(id); return; }
		/* callback consumed nothing (stream not writable): back off briefly
		 * instead of spinning on a level-triggered source */
		if (before > 0 && bytes_available(fd) == before && !cur->suspended) {
			cur->suspended = TRUE;
			dispatch_suspend(src);
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_MSEC), sfb_queue(), ^{
				struct fd_watch *w2 = g_hash_table_lookup(fd_watches, GUINT_TO_POINTER(id));
				if (w2 && w2->suspended) {   /* else removed (and resumed) meanwhile */
					w2->suspended = FALSE;
					dispatch_resume(w2->src);
				}
			});
		}
	});
	dispatch_resume(src);
	return id;
}

void sipe_backend_fd_watch_remove(guint id)
{
	struct fd_watch *w = fd_watches ? g_hash_table_lookup(fd_watches, GUINT_TO_POINTER(id)) : NULL;
	if (!w) return;
	g_hash_table_remove(fd_watches, GUINT_TO_POINTER(id));
	if (w->suspended) dispatch_resume(w->src);   /* a suspended object must not be released */
	dispatch_source_cancel(w->src);   /* the fd is closed by the core */
	dispatch_release(w->src);
	g_free(w);
}

/* ------------------------------------------------------------------ */
/* public API (csipe.h)                                                */
/* ------------------------------------------------------------------ */

void sfb_ft_send(sfb_client *c, const char *uri, const char *path)
{
	if (!c || !uri || !path) return;
	gchar *u = g_strdup(uri), *p = g_strdup(path);
	dispatch_async(sfb_queue(), ^{
		if (c->valid && c->connected) {
			if (g_access(p, R_OK) != 0)
				sfb_emit(c, SFB_EV_NOTIFY_ERROR, "The file is unavailable", p, NULL, NULL, 0, 0, NULL);
			else if (!sipe_core_ft_create_outgoing(c->public, u, p))
				sfb_emit(c, SFB_EV_NOTIFY_ERROR, "Could not start the file transfer", p,
					 NULL, NULL, 0, 0, NULL);
		}
		g_free(u);
		g_free(p);
	});
}

void sfb_ft_accept(sfb_client *c, void *xfer, const char *save_path)
{
	if (!c || !save_path) return;
	gchar *path = g_strdup(save_path);
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_file_transfer *x = xfer;
		if (!c->valid || !xfer_alive(c, x) || !x->ft || x->finished || x->path) {
			g_free(path);
			return;
		}
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        x->file_fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | SFB_FILE_FLAGS, 0600);
#else
        x->file_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
#endif
        if (x->file_fd >= 0) x->path = path;
        else g_free(path);
		struct sipe_file_transfer *ft = x->ft;
		if (x->file_fd < 0) {
			ft_stop(x, SFB_FT_FAILED, "Could not create the file");
			if (ft->ft_request_denied) ft->ft_request_denied(ft);
			return;
		}
		ft_emit(x, SFB_FT_PROGRESS, NULL, 0);
		if (ft->ft_init) ft->ft_init(ft, x->name, x->size, x->who);   /* accepts the call */
	});
}

void sfb_ft_decline(sfb_client *c, void *xfer)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_file_transfer *x = xfer;
		if (!c->valid || !xfer_alive(c, x) || !x->ft || x->finished) return;
		struct sipe_file_transfer *ft = x->ft;
		ft_stop(x, SFB_FT_CANCELLED, "Declined");
		if (ft->ft_request_denied) ft->ft_request_denied(ft);
	});
}

void sfb_ft_cancel(sfb_client *c, void *xfer)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_file_transfer *x = xfer;
		if (!c->valid || !xfer_alive(c, x) || !x->ft || x->finished) return;
		struct sipe_file_transfer *ft = x->ft;
		ft_stop(x, SFB_FT_CANCELLED, "Cancelled");
		if (x->incoming && ft->ft_cancelled) ft->ft_cancelled(ft);
		else sfb_media_ft_hangup(c, ft);
	});
}
