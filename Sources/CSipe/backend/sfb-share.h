/* Our screen for somebody who watches it over RDP. GPLv2+. */
#ifndef SFB_SHARE_H
#define SFB_SHARE_H

#ifdef SFB_PORTABLE
#include "media-queue.h"
#else
#include <dispatch/dispatch.h>
#endif
#include <glib.h>

/* The latest picture; stays from one viewer to the next. Any thread. */
struct sfb_share_picture;
struct sfb_share_picture *sfb_share_picture_new(void);
void sfb_share_picture_set(struct sfb_share_picture *picture, const guint8 *bgrx, gsize stride,
			   guint width, guint height);
/* Was there one already? */
gboolean sfb_share_picture_ready(struct sfb_share_picture *picture);
void sfb_share_picture_unref(struct sfb_share_picture *picture);

struct sfb_share;

struct sfb_share_callbacks {
	/* on the queue: bytes for the viewer. FALSE: no more until sfb_share_resume() */
	gboolean (*output)(void *ctx, const guint8 *data, gsize len);
	/* on the queue: sfb_control, seen from the viewer. REQUESTED waits for sfb_share_control() */
	void (*control)(void *ctx, int state);
	/* on the server's own thread, only while the viewer has the control: as sfb_screen_input(),
	 * in pixels of the picture. Must not wait for the queue. */
	void (*input)(void *ctx, int kind, int x, int y, int value);
	/* on the queue, once, not after sfb_share_stop(): the viewer has gone.
	 * shown: it had got as far as being sent a picture. */
	void (*ended)(void *ctx, gboolean shown);
};

/* All of these on the queue. viewer: who it is, the full address of the device
 * (sip:user@host;opaque=user:epid:...;gruu). */
struct sfb_share *sfb_share_open(dispatch_queue_t queue, struct sfb_share_picture *picture, const char *viewer,
				  const struct sfb_share_callbacks *cb, void *ctx);
void sfb_share_input(struct sfb_share *share, const guint8 *data, gsize len);
void sfb_share_resume(struct sfb_share *share);
/* There is a new picture. Any thread. */
void sfb_share_changed(struct sfb_share *share);
/* Lets the viewer control the screen; FALSE refuses or takes the control away. */
void sfb_share_control(struct sfb_share *share, gboolean allow);
/* No callback comes after it returns. */
void sfb_share_stop(struct sfb_share *share);

#endif
