/* Viewer of a screen shared over RDP. GPLv2+. */
#ifndef SFB_RDP_H
#define SFB_RDP_H

#ifdef SFB_PORTABLE
#include "media-queue.h"
#else
#include <dispatch/dispatch.h>
#endif
#include <glib.h>

struct sfb_rdp;

struct sfb_rdp_callbacks {
	/* on the queue: bytes for the other side. FALSE is not for viewers: nobody resumes them */
	gboolean (*output)(void *ctx, const guint8 *data, gsize len);
	/* on the viewer's own thread: the whole picture, BGRX, rows of width * 4
	 * bytes. Must not wait for the queue. */
	void (*frame)(void *ctx, const guint8 *pixels, gsize len, guint width, guint height);
	/* on the queue, once, not after sfb_rdp_stop(): the sharing is over.
	 * shown: whether there was a picture. */
	void (*ended)(void *ctx, gboolean shown);
	/* on the queue: whether we may control the screen (sfb_control), and the size
	 * of the picture; when any of that has changed */
	void (*control)(void *ctx, int state, guint width, guint height);
};

/* All of these on the queue. */
struct sfb_rdp *sfb_rdp_start(dispatch_queue_t queue, const struct sfb_rdp_callbacks *cb, void *ctx);
void sfb_rdp_input(struct sfb_rdp *rdp, const guint8 *data, gsize len);
/* Gives the current picture once more. */
void sfb_rdp_refresh(struct sfb_rdp *rdp);
/* Asks the one who shares for control; FALSE takes the request back or gives the control up. */
void sfb_rdp_control(struct sfb_rdp *rdp, gboolean want);
/* As sfb_screen_input(). Goes nowhere unless we have the control. */
void sfb_rdp_user_input(struct sfb_rdp *rdp, int kind, int x, int y, int value);
/* No callback comes after it returns. */
void sfb_rdp_stop(struct sfb_rdp *rdp);

/* FreeRDP writes to our log from now on. Done by sfb_rdp_start() too. */
void sfb_rdp_init(void);

/* A message about the control for the log: "what: 08 00 …". */
void sfb_rdp_log_bytes(const char *what, const guint8 *data, gsize len);

/* PC scan code (set 1, 0x100 = extended) -> the key of SFB_INPUT_KEY, -1 if there is none:
 * on macOS the left Ctrl is Command, as in the other direction; the right one is Control. */
int sfb_rdp_key_of(guint scan);

#endif
