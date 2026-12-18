/* Screen sharing for BizLink on macOS, video based (VbSS).
 *
 * Skype for Business 2016 offers desktop sharing as two media lines in one
 * call: m=applicationsharing (RDP over ICE-TCP, the legacy path) and
 * m=video labelled applicationsharing-video (H.264, X-H264UC). When both
 * ends announce a=x-mediabw:applicationsharing-video the picture goes over
 * the video line. We negotiate both lines (the RDP one is kept open and its
 * bytes are discarded) and use our ordinary video pipeline for the picture.
 *
 * The labels / session attribute are added by small patches in the core
 * (sipe-media.c, sdpmsg.c, see vendor/README.vendor).
 */
#include "sfb-private.h"

#include "sipmsg.h"
#include "sip-transport.h"
#include "sdpmsg.h"
#include "sipe-core-private.h"
#include "sipe-media.h"
#include "sipe-utils.h"

void sfb_appshare_incoming(struct sipe_core_private *sipe_private, struct sipmsg *msg);

#define VIDEO_SSRC_COUNT 100

/* the RDP line: nobody reads it, so drain what arrives */
static void rdp_drain_cb(struct sipe_media_stream *stream)
{
	guint8 buf[4096];
	while (sipe_backend_media_stream_read(stream, buf, sizeof buf) > 0)
		;
}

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
	}
	if (video)
		sipe_media_stream_add_extra_attribute(video, presenter ? "sendonly" : "recvonly", NULL);
}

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
	if (!offers_vbss(sdp)) {
		gchar *from = sipmsg_parse_from_address(msg);
		SIPE_DEBUG_INFO("appshare: %s offers RDP only, declined", from);
		sip_transport_response(sipe_private, msg, 488, "Not Acceptable Here", NULL);
		gchar *text = g_strdup_printf("%s показывает экран по старому протоколу (RDP), "
					      "BizLink принимает только демонстрацию видеопотоком", from);
		sipe_backend_notify_error(SIPE_CORE_PUBLIC, "Демонстрация экрана", text);
		g_free(text);
		g_free(from);
		sdpmsg_free(sdp);
		return;
	}

	struct sipe_media_call *call = process_incoming_invite_call_parsed_sdp(sipe_private, msg, sdp);
	if (!call) return;
	if (!sipe_core_media_get_stream_by_id(call, "video")) {
		sipe_backend_media_hangup(call->backend_private, TRUE);
		return;
	}
	setup_streams(call, FALSE);
	SIPE_DEBUG_INFO("appshare: incoming screen sharing from %s", call->with);
	/* the UI asks the user; sfb_call_accept / sfb_call_hangup answer */
}

void sfb_share_start(sfb_client *c, const char *uri)
{
	if (!c || !uri) return;
	gchar *with = g_strdup(uri);
	dispatch_async(sfb_queue(), ^{
		if (!c->valid || !c->connected) { g_free(with); return; }
		struct sipe_core_private *sipe_private = (struct sipe_core_private *) c->public;
		struct sipe_media_call *call = sipe_media_call_new(sipe_private, with, NULL,
								   SIPE_ICE_RFC_5245, SIPE_MEDIA_CALL_NO_UI);
		g_free(with);
		if (!call) return;
		if (!sipe_media_stream_add(call, "applicationsharing", SIPE_MEDIA_APPLICATION,
					   SIPE_ICE_RFC_5245, TRUE, 0) ||
		    !sipe_media_stream_add(call, "video", SIPE_MEDIA_VIDEO,
					   SIPE_ICE_RFC_5245, TRUE, VIDEO_SSRC_COUNT)) {
			sipe_backend_notify_error(c->public, "Демонстрация экрана",
						  "Не удалось подготовить медиапотоки");
			sipe_backend_media_hangup(call->backend_private, TRUE);
			return;
		}
		setup_streams(call, TRUE);
		SIPE_DEBUG_INFO("appshare: sharing screen with %s", call->with);
		/* the INVITE goes out once both streams have gathered candidates */
	});
}
