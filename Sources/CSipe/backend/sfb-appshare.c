/* Screen sharing for BizLink, video based (VbSS).
 *
 * Skype for Business 2016 offers desktop sharing as two media lines in one
 * call: m=applicationsharing (RDP over ICE-TCP, the legacy path) and
 * m=video labelled applicationsharing-video (H.264, X-H264UC). When both
 * ends announce a=x-mediabw:applicationsharing-video the picture goes over
 * the video line. We negotiate both lines (the RDP one is kept open and its
 * bytes are discarded) and use our ordinary video pipeline for the picture.
 *
 * A single window or program, and any screen of an old client, comes with the
 * RDP line only: sfb-rdp.c shows it (SFB_RDP). With both lines
 * RDP is tried at once too, and shown until the video comes, if it ever does.
 * The picture can also move from one line to the other during the call. Our own
 * screen goes over RDP to those who decline the video line: sfb-share.c. Over RDP
 * a screen can be controlled if the one who shares it agrees; the video line has
 * nothing for that.
 *
 * The labels / session attribute are added by small patches in the core
 * (sipe-media.c, sdpmsg.c, see vendor/README.vendor).
 */
#include <stdlib.h>
#include <string.h>
#include "sfb-private.h"

#include "sipmsg.h"
#include "sip-transport.h"
#include "sdpmsg.h"
#include "sipe-core-private.h"
#include "sipe-appshare.h"
#include "sipe-dialog.h"
#include "sipe-media.h"
#include "sipe-utils.h"
#include "sipe-conf.h"
#ifdef SFB_RDP
#include "sfb-rdp.h"
#include "sfb-share.h"
#endif

void sfb_appshare_incoming(struct sipe_core_private *sipe_private, struct sipmsg *msg);
void sfb_appshare_reinvite(struct sipe_core_private *sipe_private, struct sipmsg *msg);
gboolean sfb_appshare_prefers_rdp(struct sipmsg *msg);

#define VIDEO_SSRC_COUNT 100

/* the RDP line: nobody reads it, so drain what arrives */
static void rdp_drain_cb(struct sipe_media_stream *stream)
{
	guint8 buf[4096];
	while (sipe_backend_media_stream_read(stream, buf, sizeof buf) > 0)
		;
}

#ifdef SFB_RDP
/* ------------------------------------------------------------------ */
/* a screen that comes over RDP                                        */
/* ------------------------------------------------------------------ */

/* data of the "applicationsharing" stream; freed with it */
struct rdp_view {
	struct sipe_media_stream *stream;
	struct sfb_rdp *rdp;       /* NULL until the line is connected */
	gboolean heard;            /* the sharer has answered */
	gboolean checking;         /* rdp_check_later() was called */
	volatile gint shown;       /* there was a picture */
	volatile gint paused;      /* the last picture was the sign of a pause */
	gboolean controlled;       /* the user was told about the control */
	gsize bytes;               /* received */
};

/* While the screen goes to others as video, the server of a meeting gives an RDP
 * viewer a tiny picture with the sign of a pause (32x32), and may never replace it. */
#define PAUSE_SIDE 64
#define PAUSE_WAIT 25   /* seconds: it was seen to end by itself after 17 */
#define PAUSE_TRIES 2

static gint64 pause_wait(void)
{
	const gchar *wait = g_getenv("BIZLINK_PAUSE_WAIT");   /* for the test */
	return wait ? CLAMP(atoi(wait), 1, PAUSE_WAIT) : PAUSE_WAIT;
}

/* The first picture is empty: nothing is drawn yet. */
static gboolean one_colour(const guint8 *pixels, gsize len)
{
	return len >= 8 && !memcmp(pixels, pixels + 4, len - 4);
}

static void paused_for_long(struct sipe_media_call *call);

static void rdp_view_free(gpointer data)
{
	struct rdp_view *v = data;
	sfb_rdp_stop(v->rdp);
	SIPE_DEBUG_INFO("appshare: RDP viewer closed, %" G_GSIZE_FORMAT " bytes received%s", v->bytes,
			v->paused ? ", the picture was paused" : "");
	g_free(v);
}

static gboolean rdp_output(void *ctx, const guint8 *data, gsize len)
{
	struct rdp_view *v = ctx;
	sipe_media_stream_write(v->stream, (gpointer) data, len);
	return TRUE;   /* a viewer says little: the core may keep it */
}

static void rdp_frame(void *ctx, const guint8 *pixels, gsize len, guint width, guint height)
{
	/* viewer thread; the stream and its call outlive it (sfb_rdp_stop waits) */
	struct rdp_view *v = ctx;
	struct sipe_media_call *call = v->stream->call;
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	if (width <= PAUSE_SIDE && height <= PAUSE_SIDE) {   /* what was shown before stays */
		if (c && g_atomic_int_compare_and_exchange(&v->paused, 0, 1))
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, pause_wait() * NSEC_PER_SEC), sfb_queue(), ^{
				if (c->valid && g_list_find(c->calls, call) && call->backend_private)
					paused_for_long(call);
			});
		return;
	}
	if (!g_atomic_int_get(&v->shown) && one_colour(pixels, len)) return;
	g_atomic_int_set(&v->paused, 0);
	g_atomic_int_set(&v->shown, 1);
	if (c && c->video_cb)
		c->video_cb(c->video_ctx, call, SFB_VIDEO_PIXELS, pixels, len, width, height);
}

static void view_over(struct sipe_media_stream *stream, gboolean shown);

static void rdp_ended(void *ctx, gboolean shown)
{
	view_over(((struct rdp_view *) ctx)->stream, shown);   /* frees ctx */
}

static void tell_control(struct sipe_media_call *call, int state, guint width, guint height)
{
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	/* the sign of a pause is not shown: there is nothing to point at */
	if (width <= PAUSE_SIDE && height <= PAUSE_SIDE) width = height = 0;
	sfb_emit(c, SFB_EV_CALL_CONTROL, call->with, NULL, NULL, NULL, state, (int64_t) width << 16 | height, call);
}

static void rdp_control(void *ctx, int state, guint width, guint height)
{
	struct rdp_view *v = ctx;
	v->controlled = state != SFB_CONTROL_NONE;
	tell_control(v->stream->call, state, width, height);
}

static void rdp_read_cb(struct sipe_media_stream *stream)
{
	struct rdp_view *v = sipe_media_stream_get_data(stream);
	guint8 buf[4096];
	gssize n;
	if (!v || !v->rdp) return;   /* waits in the stream's buffer */
	while ((n = sipe_backend_media_stream_read(stream, buf, sizeof buf)) > 0) {
		v->heard = TRUE;
		v->bytes += (gsize) n;
		sfb_rdp_input(v->rdp, buf, (gsize) n);
	}
}

/* The line is connected and the answer is sent: the viewer speaks first. */
static void rdp_writable_cb(struct sipe_media_stream *stream)
{
	static const struct sfb_rdp_callbacks callbacks = { rdp_output, rdp_frame, rdp_ended, rdp_control };
	struct rdp_view *v = sipe_media_stream_get_data(stream);
	if (!v || v->rdp) return;
	SIPE_DEBUG_INFO_NOFORMAT("appshare: RDP line connected, starting the viewer");
	v->rdp = sfb_rdp_start(sfb_queue(), &callbacks, v);
	if (v->rdp) {
		rdp_read_cb(stream);
		return;
	}
	/* not from inside the stream's own callback */
	struct sipe_media_call *call = stream->call;
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	dispatch_async(sfb_queue(), ^{
		if (!g_list_find(c->calls, call) || !call->backend_private) return;
		struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
		if (rdp && rdp->read_cb == rdp_read_cb) view_over(rdp, FALSE);
	});
}

/* The viewer goes, the line stays: what still comes over it is thrown away. */
static void stop_viewing(struct sipe_media_stream *stream)
{
	struct rdp_view *v = sipe_media_stream_get_data(stream);
	if (v && v->controlled) tell_control(stream->call, SFB_CONTROL_NONE, 0, 0);
	stream->read_cb = rdp_drain_cb;
	stream->writable_cb = NULL;
	sipe_media_stream_set_data(stream, NULL, NULL);
	rdp_drain_cb(stream);
}

static void could_not_open(struct sipe_media_call *call)
{
	sipe_backend_notify_error((struct sipe_core_public *) sipe_media_get_sipe_core_private(call),
				  "Screen sharing", "Could not open the screen shared over RDP");
	sipe_backend_media_hangup(call->backend_private, TRUE);
}

/* The RDP connection is over, or could not be made. */
static void view_over(struct sipe_media_stream *stream, gboolean shown)
{
	struct sipe_media_call *call = stream->call;
	if (sipe_core_media_get_stream_by_id(call, "video")) {
		/* the sharer goes back to the video, or has only paused it */
		stop_viewing(stream);
	} else if (shown) {
		sipe_backend_media_hangup(call->backend_private, TRUE);
	} else {
		could_not_open(call);
	}
}

static void view_over_rdp(struct sipe_media_stream *stream)
{
	struct rdp_view *v = g_new0(struct rdp_view, 1);
	v->stream = stream;
	sipe_media_stream_set_data(stream, v, rdp_view_free);
	stream->read_cb = rdp_read_cb;
	stream->writable_cb = rdp_writable_cb;
}

static struct rdp_view *viewing_over_rdp(struct sipe_media_call *call)
{
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	return rdp && rdp->read_cb == rdp_read_cb ? sipe_media_stream_get_data(rdp) : NULL;
}

/* The viewer began while the sharer was still trying the video. What it said then
 * may be waiting for the sharer, or may have been thrown away: if there is no
 * answer soon after the change to RDP, say it once more. */
static void rdp_check_later(struct sipe_media_call *call, struct rdp_view *view)
{
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	if (view->checking || view->heard || !view->rdp) return;
	view->checking = TRUE;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), sfb_queue(), ^{
		if (!c->valid || !g_list_find(c->calls, call) || !call->backend_private) return;
		struct rdp_view *v = viewing_over_rdp(call);
		if (!v || !v->checking || v->heard || !v->rdp) return;
		SIPE_DEBUG_INFO_NOFORMAT("appshare: no answer over RDP, connecting once more");
		sfb_rdp_stop(v->rdp);
		v->rdp = NULL;
		rdp_writable_cb(v->stream);
	});
}

/* The first video picture after sfb_media_watch_video(). */
void sfb_appshare_video_came(struct sipe_media_call *call)
{
	struct rdp_view *v = viewing_over_rdp(call);
	if (!v) return;
	SIPE_DEBUG_INFO_NOFORMAT("appshare: the video has come, the screen goes over it");
	stop_viewing(v->stream);
	sfb_video_request_keyframe(sfb_client_of((struct sipe_core_public *)
				   sipe_media_get_sipe_core_private(call)), call);
}

/* Which line carries the picture we are shown can change during the call: SfB
 * can go over to RDP (a window after the whole screen) and may come back. The
 * new state is in a re-INVITE: a line that is out of use has port 0 or is
 * inactive. Safe to call when nothing changed. */
void sfb_appshare_follow(struct sipe_media_call *call)
{
	if (sipe_appshare_get_role(call) != SIPE_APPSHARE_ROLE_VIEWER) return;
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(call, "video");
	gboolean viewing = rdp && rdp->read_cb == rdp_read_cb;

	if (video && !sipe_backend_stream_is_held(video)) {
		/* promised is not sent: RDP stays until there is a picture */
		if (viewing) sfb_media_watch_video(call);
		return;
	}
	if (viewing && !video) rdp_check_later(call, sipe_media_stream_get_data(rdp));
	if (viewing || (rdp && sipe_backend_stream_is_held(rdp))) return;   /* or everything is on hold */
	if (rdp && rdp->read_cb != rdp_drain_cb) return;   /* somebody else has the line */
	if (!rdp || sfb_media_stream_failed(rdp)) {
		SIPE_DEBUG_INFO_NOFORMAT("appshare: the video line is gone, and there is no RDP line to go over to");
		if (!video) could_not_open(call);
		return;
	}
	SIPE_DEBUG_INFO_NOFORMAT("appshare: the screen goes over RDP now");
	view_over_rdp(rdp);
	if (sipe_media_stream_is_writable(rdp)) rdp_writable_cb(rdp);   /* else when it connects */
	sfb_media_share_check(call);
}

/* ------------------------------------------------------------------ */
/* our screen over RDP                                                 */
/* ------------------------------------------------------------------ */

#define MAX_VIEWERS 5   /* one after the other, in a call */

/* data of the "applicationsharing" stream; freed with it */
struct rdp_show {
	struct sipe_media_stream *stream;
	struct sfb_share *share;             /* NULL until the viewer speaks */
	struct sfb_share_picture *picture;
	guint viewers;
	gboolean controlled;                 /* the user was told about the control */
};

/* call -> the picture: the calls whose screen goes over RDP. Any thread. */
static GMutex shows_lock;
static GHashTable *shows;

static void show_free(gpointer data)
{
	struct rdp_show *v = data;
	g_mutex_lock(&shows_lock);
	g_hash_table_remove(shows, v->stream->call);
	g_mutex_unlock(&shows_lock);
	sfb_share_stop(v->share);
	sfb_share_picture_unref(v->picture);
	g_free(v);
}

static gboolean show_output(void *ctx, const guint8 *data, gsize len)
{
	return sipe_media_stream_write(((struct rdp_show *) ctx)->stream, (gpointer) data, len);
}

static void show_control(void *ctx, int state)
{
	struct rdp_show *v = ctx;
	v->controlled = state != SFB_CONTROL_NONE;
	tell_control(v->stream->call, state, 0, 0);
}

static void show_input(void *ctx, int kind, int x, int y, int value)
{
	/* the server's thread; the call outlives it (sfb_share_stop waits) */
	struct sipe_media_call *call = ((struct rdp_show *) ctx)->stream->call;
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	if (c && c->input_cb) c->input_cb(c->input_ctx, call, kind, x, y, value);
}

static void show_ended(void *ctx, gboolean shown)
{
	struct rdp_show *v = ctx;
	SIPE_DEBUG_INFO("appshare: the viewer over RDP has gone%s", shown ? "" : ", it has seen nothing");
	sfb_share_stop(v->share);
	v->share = NULL;   /* it may connect again */
	if (v->controlled) show_control(v, SFB_CONTROL_NONE);
}

/* The device that has answered. SfB knows itself by it among the viewers. */
static const gchar *address_of(struct sipe_media_call *call)
{
	struct sip_dialog *dialog = sipe_media_get_sip_dialog(call);
	const gchar *device = dialog ? dialog->request : NULL;
	return device && g_str_has_prefix(device, "sip:") && strstr(device, "gruu") ? device : call->with;
}

static void show_read_cb(struct sipe_media_stream *stream)
{
	static const struct sfb_share_callbacks callbacks = { show_output, show_control, show_input, show_ended };
	struct rdp_show *v = sipe_media_stream_get_data(stream);
	guint8 buf[4096];
	gssize n;
	/* waits in the stream's buffer: the size of the screen is said at once */
	if (!v || (!v->share && !sfb_share_picture_ready(v->picture))) return;
	while ((n = sipe_backend_media_stream_read(stream, buf, sizeof buf)) > 0) {
		if (!v->share && v->viewers < MAX_VIEWERS) {
			v->viewers++;
			SIPE_DEBUG_INFO_NOFORMAT("appshare: the viewer speaks over RDP, starting the server");
			v->share = sfb_share_open(sfb_queue(), v->picture, address_of(stream->call), &callbacks, v);
		}
		if (v->share) sfb_share_input(v->share, buf, (gsize) n);
	}
}

static void show_writable_cb(struct sipe_media_stream *stream)
{
	struct rdp_show *v = sipe_media_stream_get_data(stream);
	if (v && v->share) sfb_share_resume(v->share);
}

/* until it is known which line the viewer takes */
static void keep_cb(SIPE_UNUSED_PARAMETER struct sipe_media_stream *stream) {}

static struct rdp_show *showing_over_rdp(struct sipe_media_call *call)
{
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	return rdp && rdp->read_cb == show_read_cb ? sipe_media_stream_get_data(rdp) : NULL;
}

/* Our screen has no video line: the other side has declined it, or we have not offered it. FALSE: no RDP line either. */
gboolean sfb_appshare_show_over_rdp(struct sipe_media_call *call)
{
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	if (!rdp || sfb_media_stream_failed(rdp)) return FALSE;
	if (rdp->read_cb != keep_cb && rdp->read_cb != rdp_drain_cb) return TRUE;   /* in use already */
	SIPE_DEBUG_INFO_NOFORMAT("appshare: without a video line our screen goes over RDP");
	struct rdp_show *v = g_new0(struct rdp_show, 1);
	v->stream = rdp;
	v->picture = sfb_share_picture_new();
	g_mutex_lock(&shows_lock);
	if (!shows) shows = g_hash_table_new(NULL, NULL);
	g_hash_table_insert(shows, call, v->picture);
	g_mutex_unlock(&shows_lock);
	sipe_media_stream_set_data(rdp, v, show_free);
	rdp->read_cb = show_read_cb;
	rdp->writable_cb = show_writable_cb;
	return TRUE;
}

/* Our screen goes as video: what comes over the RDP line is thrown away. */
void sfb_appshare_shown_as_video(struct sipe_media_call *call)
{
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	if (!rdp || rdp->read_cb != keep_cb) return;
	rdp->read_cb = rdp_drain_cb;
	rdp_drain_cb(rdp);
}

gboolean sfb_appshare_wants_picture(void *call)
{
	g_mutex_lock(&shows_lock);
	gboolean wants = shows && g_hash_table_contains(shows, call);
	g_mutex_unlock(&shows_lock);
	return wants;
}

gboolean sfb_appshare_picture(void *call, const guint8 *bgrx, gsize stride, guint w, guint h)
{
	g_mutex_lock(&shows_lock);   /* keeps the picture */
	struct sfb_share_picture *picture = shows ? g_hash_table_lookup(shows, call) : NULL;
	if (picture) sfb_share_picture_set(picture, bgrx, stride, w, h);
	g_mutex_unlock(&shows_lock);
	return picture != NULL;
}

void sfb_appshare_picture_came(struct sipe_media_call *call)
{
	struct rdp_show *v = showing_over_rdp(call);
	if (!v) return;
	if (v->share) sfb_share_changed(v->share);
	else show_read_cb(v->stream);   /* the viewer may be waiting for it */
}

void sfb_appshare_refresh(struct sipe_media_call *call)
{
	struct rdp_view *v = viewing_over_rdp(call);
	if (v && v->rdp) sfb_rdp_refresh(v->rdp);
}

void sfb_appshare_control(struct sipe_media_call *call, gboolean want)
{
	struct rdp_view *v = viewing_over_rdp(call);
	if (v && v->rdp) sfb_rdp_control(v->rdp, want);
	struct rdp_show *ours = showing_over_rdp(call);
	if (ours && ours->share) sfb_share_control(ours->share, want);
}

void sfb_appshare_input(struct sipe_media_call *call, int kind, int x, int y, int value)
{
	struct rdp_view *v = viewing_over_rdp(call);
	if (v && v->rdp) sfb_rdp_user_input(v->rdp, kind, x, y, value);
}
#endif

static void setup_streams(struct sipe_media_call *call, gboolean presenter)
{
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(call, "video");

	if (rdp) {
		sipe_media_stream_add_extra_attribute(rdp, "x-applicationsharing-session-id", "1");
		sipe_media_stream_add_extra_attribute(rdp, "x-applicationsharing-role",
						      presenter ? "sharer" : "viewer");
		sipe_media_stream_add_extra_attribute(rdp, "x-applicationsharing-media-type", "rdp");
		sipe_media_stream_add_extra_attribute(rdp, "x-applicationsharing-contentflow",
						      presenter ? "sendonly" : "recvonly");
		rdp->read_cb = rdp_drain_cb;
#ifdef SFB_RDP
		if (presenter) rdp->read_cb = keep_cb;
#endif
	}
	if (video)
		sipe_media_stream_add_extra_attribute(video, presenter ? "sendonly" : "recvonly", NULL);
}

/* SfB offers a screen twice, over RDP alone and with video. The video is better,
 * but between networks it may never start, and SfB waits 15 s before it goes
 * over to RDP. Usually RDP shows the picture meanwhile. If it did not either, the
 * next screen of this person is taken over RDP alone, until the restart.
 * Used on sfb_queue() only. */
static GHashTable *silent_video;

gboolean sfb_appshare_prefers_rdp(struct sipmsg *msg)
{
	gchar *from = sipmsg_parse_from_address(msg);
	gboolean silent = silent_video && from && g_hash_table_contains(silent_video, from);
	g_free(from);
	return silent;
}

#ifdef SFB_RDP
void sfb_appshare_video_silent(struct sipe_media_call *call)
{
	const gchar *who = call->with;
	struct rdp_view *v = viewing_over_rdp(call);
	if (!who || (v && g_atomic_int_get(&v->shown))) return;
	if (!silent_video) silent_video = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_hash_table_add(silent_video, g_strdup(who));
	SIPE_DEBUG_INFO("appshare: the video of %s never came, the next screen is taken over RDP", who);
}
#endif

static gboolean offers_vbss(struct sdpmsg *sdp)
{
	for (GSList *i = sdp->media; i; i = i->next) {
		struct sdpmedia *m = i->data;
		if (m->port && sipe_strequal(m->name, "video") &&
		    sipe_strequal(sipe_utils_nameval_find(m->attributes, "label"),
				  "applicationsharing-video"))
			return TRUE;
	}
	return FALSE;
}

void sfb_appshare_incoming(struct sipe_core_private *sipe_private, struct sipmsg *msg)
{
	struct sdpmsg *sdp = sdpmsg_parse_msg(msg->body);
	if (!sdp) {
		sip_transport_response(sipe_private, msg, 488, "Not Acceptable Here", NULL);
		return;
	}
	gboolean video = offers_vbss(sdp);
#ifndef SFB_RDP
	if (!video) {
		gchar *from = sipmsg_parse_from_address(msg);
		SIPE_DEBUG_INFO("appshare: %s offers RDP only, declined", from);
		sip_transport_response(sipe_private, msg, 488, "Not Acceptable Here", NULL);
		gchar *text = g_strdup_printf("%s shares the screen with the old protocol (RDP), "
					      "BizLink accepts only video screen sharing", from);
		sipe_backend_notify_error(SIPE_CORE_PUBLIC, "Screen sharing", text);
		g_free(text);
		g_free(from);
		sdpmsg_free(sdp);
		return;
	}
#endif

	struct sipe_media_call *call = process_incoming_invite_call_parsed_sdp(sipe_private, msg, sdp);
	if (!call) return;
	struct sipe_media_stream *rdp = sipe_core_media_get_stream_by_id(call, "applicationsharing");
	if (video ? !sipe_core_media_get_stream_by_id(call, "video") : !rdp) {
		sipe_backend_media_hangup(call->backend_private, TRUE);
		return;
	}
	setup_streams(call, FALSE);
#ifdef SFB_RDP
	if (rdp) view_over_rdp(rdp);
	if (video) sfb_media_watch_video(call);
#endif
	SIPE_DEBUG_INFO("appshare: incoming screen sharing from %s, over %s", call->with, video ? "video" : "RDP");
	/* the UI asks the user; sfb_call_accept / sfb_call_hangup answer */
}

/* a further INVITE of a sharing call */
void sfb_appshare_reinvite(struct sipe_core_private *sipe_private, struct sipmsg *msg)
{
	struct sipe_media_call *call = g_hash_table_lookup(sipe_private->media_calls, sipmsg_find_call_id_header(msg));
	gboolean had_video = call && sipe_core_media_get_stream_by_id(call, "video");
	call = process_incoming_invite_call(sipe_private, msg, msg->body);
	if (!call || !call->backend_private) return;
	if (sipe_appshare_get_role(call) != SIPE_APPSHARE_ROLE_VIEWER) return;
	struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(call, "video");
	if (video && !had_video)   /* the answer goes out once it has its candidates */
		sipe_media_stream_add_extra_attribute(video, "recvonly", NULL);
#ifdef SFB_RDP
	sfb_appshare_follow(call);
#endif
}

#ifdef SFB_RDP
/* ------------------------------------------------------------------ */
/* the screen shown in a meeting ([MS-CONFAS])                         */
/* ------------------------------------------------------------------ */

/* The roster says who shows a screen; the picture is given by the meeting's
 * application sharing server, which we call as a viewer. We offer RDP alone: the
 * server then has everybody use RDP, as with any viewer without video. So it is
 * called only when the user wants to look, and asks once for each presenter. */

static struct sipe_media_call *meeting_call(sfb_client *c, struct sfb_chat *chat)
{
	return chat->screen && g_list_find(c->calls, chat->screen) ? chat->screen : NULL;
}

static gint same_uri(gconstpointer a, gconstpointer b) { return g_ascii_strcasecmp(a, b); }

static struct sipe_media_call *meeting_call_new(sfb_client *c, struct sfb_chat *chat)
{
	const gchar *focus = sipe_core_chat_id(c->public, chat->session);
	gchar *uri = focus ? sipe_conf_build_uri(focus, "applicationsharing") : NULL;
	if (!uri) return NULL;
	struct sipe_media_call *call = sipe_media_call_new((struct sipe_core_private *) c->public, uri, NULL,
							   SIPE_ICE_RFC_5245, SIPE_MEDIA_CALL_NO_UI);
	g_free(uri);
	return call;
}

/* Our coming made the server take everybody over to RDP, and that ends the pause.
 * If it has not, call once more: a viewer who comes later may get the picture. */
static void paused_for_long(struct sipe_media_call *call)
{
	struct rdp_view *v = viewing_over_rdp(call);
	if (!v || !g_atomic_int_get(&v->paused)) return;
	sfb_client *c = sfb_client_of((struct sipe_core_public *) sipe_media_get_sipe_core_private(call));
	SIPE_DEBUG_INFO("appshare: the picture is still paused, %" G_GSIZE_FORMAT " bytes received", v->bytes);
	if (g_atomic_int_get(&v->shown)) return;   /* the presenter has paused it */
	for (GList *l = c->chats; l; l = l->next) {
		struct sfb_chat *chat = l->data;
		if (chat->screen != call) continue;
		if (!chat->presenters || !chat->session || chat->screen_tries >= PAUSE_TRIES) return;
		struct sipe_media_call *next = meeting_call_new(c, chat);
		if (!next) return;
		chat->screen_tries++;
		SIPE_DEBUG_INFO("appshare: calling the server of the meeting again (%u)", chat->screen_tries);
		chat->screen = next;
		sfb_media_meeting_offer(next, TRUE);
		sfb_media_meeting_drop(call);   /* its BYE goes first: the new call is still gathering */
		return;
	}
}

static void meeting_check(sfb_client *c, struct sfb_chat *chat)
{
	struct sipe_media_call *call = meeting_call(c, chat);
	if (!chat->presenters) {
		g_clear_pointer(&chat->screen_for, g_free);
		if (call) {
			SIPE_DEBUG_INFO_NOFORMAT("appshare: nobody shows a screen in the meeting any more");
			sfb_media_meeting_drop(call);
		}
		return;
	}
	if (call || (chat->screen_for && g_slist_find_custom(chat->presenters, chat->screen_for, same_uri)))
		return;

	g_free(chat->screen_for);
	chat->screen_tries = 0;
	chat->screen_for = g_strdup(chat->presenters->data);
	SIPE_DEBUG_INFO("appshare: %s shows a screen in the meeting", chat->screen_for);
	call = meeting_call_new(c, chat);
	if (!call) return;
	chat->screen = call;
	sfb_media_meeting_offer(call, FALSE);
}

void sfb_appshare_meeting_check(sfb_client *c, struct sfb_chat *chat)
{
	dispatch_async(sfb_queue(), ^{   /* not in the middle of what the core is doing */
		if (c->valid && c->connected && g_list_find(c->chats, chat) && chat->session)
			meeting_check(c, chat);
	});
}

void sfb_appshare_meeting_ended(sfb_client *c, struct sipe_media_call *call, gboolean by_user)
{
	for (GList *l = c->chats; l; l = l->next) {
		struct sfb_chat *chat = l->data;
		if (chat->screen != call) continue;
		if (by_user) {   /* does not want to see the one who shows now */
			g_free(chat->screen_for);
			chat->screen_for = chat->presenters ? g_strdup(chat->presenters->data) : NULL;
			return;
		}
		chat->screen = NULL;
		/* another person may have taken the place of the one we watched */
		if (c->valid) sfb_appshare_meeting_check(c, chat);
		return;
	}
}

void sfb_appshare_meeting_closed(sfb_client *c, struct sfb_chat *chat)
{
	struct sipe_media_call *call = meeting_call(c, chat);
	g_slist_free_full(chat->presenters, g_free);
	chat->presenters = NULL;
	chat->screen = NULL;
	if (call) sfb_media_meeting_drop(call);
}

void sfb_appshare_meeting_join(struct sipe_media_call *call)
{
	struct sipe_media_stream *rdp = sipe_media_stream_add(call, "applicationsharing", SIPE_MEDIA_APPLICATION,
							      SIPE_ICE_RFC_5245, TRUE, 0);
	if (!rdp) {
		could_not_open(call);
		return;
	}
	sipe_media_stream_add_extra_attribute(rdp, "connection", "new");
	sipe_media_stream_add_extra_attribute(rdp, "setup", "active");
	setup_streams(call, FALSE);
	view_over_rdp(rdp);
	/* the INVITE goes out once the stream has gathered candidates */
}
#endif

/* A meeting has a server for screens apart from the one for sound. The latter takes a
 * second call from us for a replacement of the first ("User is replaced") and ends the
 * first: our screen goes to the former. NULL: not a meeting. */
static gchar *screens_of_meeting(sfb_client *c, const gchar *uri)
{
	static const gchar sound[] = ";opaque=app:conf:audio-video:";
	gchar *lower = g_ascii_strdown(uri, -1), *screens = NULL;
	const gchar *at = strstr(lower, sound);
	if (at) {
		gsize head = (gsize) (at - lower);
		for (GList *l = c->calls; l; l = l->next) {   /* the UI has it in small letters */
			struct sipe_media_call *call = l->data;
			if (call->with && !g_ascii_strcasecmp(call->with, uri)) { uri = call->with; break; }
		}
		screens = g_strdup_printf("%.*s;opaque=app:conf:applicationsharing:%s",
					  (int) head, uri, uri + head + strlen(sound));
	}
	g_free(lower);
	return screens;
}

void sfb_share_start(sfb_client *c, const char *uri, bool over_rdp)
{
	if (!c || !uri) return;
	gchar *asked = g_strdup(uri);
	dispatch_async(sfb_queue(), ^{
		if (!c->valid || !c->connected) { g_free(asked); return; }
		gchar *screens = screens_of_meeting(c, asked);
		gchar *with = screens ? screens : g_strdup(asked);
		gboolean in_meeting = screens != NULL;
		g_free(asked);
#ifdef SFB_RDP
		/* those who came with RDP alone see it too, and nobody has to change the line */
		gboolean rdp = over_rdp || in_meeting;
#else
		gboolean rdp = FALSE;
		(void) over_rdp;
		(void) in_meeting;
#endif
		struct sipe_core_private *sipe_private = (struct sipe_core_private *) c->public;
		struct sipe_media_call *call = sipe_media_call_new(sipe_private, with, NULL,
								   SIPE_ICE_RFC_5245, SIPE_MEDIA_CALL_NO_UI);
		g_free(with);
		if (!call) return;
		if (!sipe_media_stream_add(call, "applicationsharing", SIPE_MEDIA_APPLICATION,
					   SIPE_ICE_RFC_5245, TRUE, 0) ||
		    (!rdp && !sipe_media_stream_add(call, "video", SIPE_MEDIA_VIDEO,
						    SIPE_ICE_RFC_5245, TRUE, VIDEO_SSRC_COUNT))) {
			sipe_backend_notify_error(c->public, "Screen sharing",
						  "Could not prepare the media streams");
			sipe_backend_media_hangup(call->backend_private, TRUE);
			return;
		}
		setup_streams(call, TRUE);
#ifdef SFB_RDP
		if (rdp) {   /* offered as SfB offers a window */
			struct sipe_media_stream *line = sipe_core_media_get_stream_by_id(call, "applicationsharing");
			sipe_media_stream_add_extra_attribute(line, "setup", in_meeting ? "active" : "passive");
			sipe_media_stream_add_extra_attribute(line, "connection", "new");
			sipe_media_stream_add_extra_attribute(line, "mid", "1");
			sfb_appshare_show_over_rdp(call);
		}
#endif
		SIPE_DEBUG_INFO("appshare: sharing screen with %s", call->with);
		/* the INVITE goes out once both streams have gathered candidates */
	});
}
