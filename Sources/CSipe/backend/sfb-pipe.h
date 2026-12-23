/* A socket pair between a call and FreeRDP, which wants a socket. GPLv2+. */
#ifndef SFB_PIPE_H
#define SFB_PIPE_H

#ifdef SFB_PORTABLE
#include "media-queue.h"
#else
#include <dispatch/dispatch.h>
#endif
#include <glib.h>

struct sfb_pipe;

/* On the queue: bytes FreeRDP has sent. FALSE: no more until sfb_pipe_resume().
 * May close the pipe. */
typedef gboolean (*sfb_pipe_output)(void *ctx, const guint8 *data, gsize len);

/* All of these on the queue. *peer: FreeRDP's end, the caller's to close.
 * buffer: how much may lie in the socket on its way out. */
struct sfb_pipe *sfb_pipe_open(dispatch_queue_t queue, int buffer, sfb_pipe_output output, void *ctx, int *peer);
/* Bytes for FreeRDP; waits for nothing. */
void sfb_pipe_write(struct sfb_pipe *p, const guint8 *data, gsize len);
void sfb_pipe_resume(struct sfb_pipe *p);
/* FreeRDP finds its end closed. */
void sfb_pipe_shutdown(struct sfb_pipe *p);
/* The other end, when FreeRDP has not taken it. */
void sfb_pipe_close_peer(int fd);
/* No output comes after it returns. */
void sfb_pipe_close(struct sfb_pipe *p);

#endif
