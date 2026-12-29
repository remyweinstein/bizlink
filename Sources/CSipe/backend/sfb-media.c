/*
 * Media backend for SIPE on macOS (phase 2: audio calls).
 *
 * Replaces purple-media.c (Farstream/GStreamer):
 *   ICE / MS-TURN  -> libnice, NICE_COMPATIBILITY_OC2007R2, own GMainContext thread
 *   SRTP           -> libsrtp2, AES_CM_128_HMAC_SHA1_80 (keys negotiated by the core)
 *   RTP + G.711    -> here
 *   audio devices  -> sfb-audio.c (VoiceProcessingIO)
 *
 * Threads:
 *   sfb_queue   - SIPE core and every sipe_backend_* function below
 *   nice thread - libnice signals and packet reception (decode -> playback ring)
 *   audio send  - 20 ms capture frames -> encode -> SRTP -> nice_agent_send
 * libnice signal handlers never touch core objects: they look streams up by
 * id on sfb_queue, so a stream freed in the meantime is simply ignored.
 *
 * GPLv2+.
 */
#include "sfb-private.h"
#include "sfb-audio.h"
#include "sfb-g722.h"
#include "sfb-record.h"
#include "sipe-appshare.h"

#include <agent.h>
#include <debug.h>
#include <srtp2/srtp.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#ifdef _WIN32
#include <openssl/rand.h>
static uint32_t media_random(void) {
    uint32_t n;
    if (RAND_bytes((unsigned char *)&n, sizeof n) != 1) g_error("No secure random source");
    return n;
}
#define arc4random media_random
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <stdlib.h>

#include "sipe-utils.h"
#include "sipe-media.h"
#include "sfb-media.h"

void sfb_core_media_stream_give_up(struct sipe_media_stream *stream);   /* vendor patch */

/* ------------------------------------------------------------------ */
/* types                                                               */
/* ------------------------------------------------------------------ */

struct sipe_backend_codec {
	int id;
	gchar *name;
	SipeMediaType type;
	guint clock_rate;
	guint channels;
	GList *params;   /* struct sipnameval* */
};

struct sipe_backend_candidate {
	gchar *foundation;
	SipeComponentType component;
	SipeCandidateType type;
	SipeNetworkProtocol proto;
	gchar *ip;
	guint port;
	gchar *base_ip;
	guint base_port;
	guint32 priority;
	gchar *username;
	gchar *password;
};

struct relay {
	gchar *ip;
	guint port;
	NiceRelayType type;
	gchar *username;
	gchar *password;
};

/* audio codecs; G.722 runs the device at 16 kHz but its RTP clock is 8000 (RFC 3551) */
enum { LAW_NONE = 0, LAW_ULAW, LAW_ALAW, LAW_G722 };

/* received bytes of a reliable (data) stream: nice thread -> sfb_queue */
struct rxbuf {
	GMutex lock;
	GByteArray *data;
};

/* Lync x-data over RTP, as Farstream's rtpxdatapay: payload is raw stream
 * bytes, at most 1200 per packet, 90 kHz clock, SRTP when keyed. */
#define XDATA_MAX_PAYLOAD 1200

/* RTP session state shared between the audio-send queue and the nice thread */
struct rtp {
	GMutex lock;
	NiceAgent *agent;
	guint sid;
	srtp_t out, in;
	gboolean require_encryption;
	int pt;            /* negotiated send payload type */
	int law;
	uint32_t ssrc;
	uint16_t seq;
	uint32_t ts;
	uint32_t packets, octets;
	/* data channel: one x-data packet already numbered and SRTP-protected
	 * that libnice would not take yet. It goes out before anything else:
	 * dropping it would leave a hole in the sequence, which Skype for
	 * Business treats as a broken transfer and hangs up. */
	guint8 *xpending;
	gint xpending_len;
	unsigned frames;
	gboolean held;
	gchar *cname;
	struct sfb_audio *audio;
	unsigned audio_rate;       /* device rate: 16000 for G.722, else 8000 */
	struct sfb_record *record; /* of the call, while it is being recorded */
	sfb_g722_state g722_enc, g722_dec;
	int16_t up_last;           /* last 8 kHz sample, for 8 -> 16 kHz interpolation */
	guint64 rx_packets, rx_dropped;
	guint rx_any, rx_rtcp, reports, reports_failed;   /* for the log when no picture comes */
	guint asked;               /* which video request is in use, see screen_request_write() */
	gboolean watched;          /* tell sfb-appshare.c about the next picture */
	guint32 peer_sent;         /* packets the peer says it has sent (its SR) */
	struct rxbuf *rx;          /* data streams: depayloaded bytes */

	/* from a conference: whose sound or picture it is, the first CSRC ([MS-RTP] 2.2.1) */
	gboolean mixed;
	guint uid;
	guint32 speaker;           /* a media source, 0 = nobody */
	gint64 speaker_at;
	gboolean speaker_watched;

	/* video (X-H264UC) */
	gboolean video;
	gboolean mux;              /* VbSS: rtcp-mux offered, RTCP also on component 1 */
	void *call;                /* sipe_media_call*, the key Swift knows */
	sfb_client *client;
	uint32_t ts_base;
	GByteArray *au;            /* access unit being reassembled (AVCC) */
	uint32_t au_ts;
	gboolean au_broken;
	gint fu_pos;               /* offset of the FU-A NAL being built, -1 none */
	gboolean have_seq;
	uint16_t last_seq;
	uint32_t remote_ssrc;
	gint64 last_pli_us;
	guint fb_count;            /* key-frame requests / VSRs received */
	gint64 last_key_req_us;
	gint64 last_loss_log_us;
	guint32 last_cum_lost;
	guint paced;               /* video packets sent, for pacing */
	gboolean screen;           /* VbSS screen share, not a camera */
	guint16 rx_w, rx_h;        /* received picture size (from the peer's SPS) */
	/* RFC 3550 reception statistics, for our receiver report */
	gboolean rr_init;
	guint16 rr_max_seq;
	guint32 rr_cycles, rr_base_seq, rr_received, rr_expected_prior, rr_received_prior;
	double rr_jitter;
	gint64 rr_last_transit;
	guint32 rr_lsr;            /* middle 32 bits of the peer's last SR */
	gint64 rr_lsr_at;          /* when it arrived (monotonic us) */
	gint64 rx_t0;
	guint64 rx_octets;
	guint rx_frames;
	guint16 lay_w, lay_h;      /* picture size from our SPS, for the layout SEI */
	gint64 lay_t0;             /* bitrate/frame-rate estimate for the layout SEI */
	guint64 lay_octets;
	guint lay_frames;
};

/* 8 kHz -> 16 kHz, linear interpolation; out holds 2 * n samples */
static void upsample(int16_t *last, const int16_t *in, size_t n, int16_t *out)
{
	for (size_t i = 0; i < n; i++) {
		out[2 * i] = (int16_t) (((int) *last + in[i]) / 2);
		out[2 * i + 1] = in[i];
		*last = in[i];
	}
}

/* 16 kHz -> 8 kHz by averaging pairs; out holds n / 2 samples */
static void downsample(const int16_t *in, size_t n, int16_t *out)
{
	for (size_t i = 0; i + 1 < n; i += 2)
		out[i / 2] = (int16_t) (((int) in[i] + in[i + 1]) / 2);
}

struct sipe_backend_media_stream {
	guint uid;
	gboolean reliable;         /* data channel (file transfer): ICE-TCP */
	/* Incoming file offer not yet accepted: the peer's candidates wait here.
	 * The sender can't open its Edge relay to us before our answer, so checks
	 * started now only fail after ~10 s and the offer dies while the user is
	 * still reading it. */
	GSList *deferred[3];
	gchar *deferred_user, *deferred_pass;
	guint n_comp;
	struct rxbuf *rx;
	gboolean writable_signalled;
	struct sipe_media_stream *stream;
	struct sipe_backend_media *media;
	SipeMediaType type;
	NiceAgent *agent;
	guint sid;
	gboolean gathered;
	gboolean initialized_fired;
	gboolean local_hold, remote_hold;
	gboolean remote_silent, silent_told;   /* video: their camera is off */
	gboolean selected[3];      /* by component */
	gboolean ready[3];
	gboolean failed;
	GList *remote_codecs;      /* negotiated, struct sipe_backend_codec* */
	struct rtp *rtp;
	gboolean audio_started;
	dispatch_source_t video_timer;   /* RTCP + VSR for video streams */
	gboolean video_announced;
};

struct sipe_backend_media {
	sfb_client *client;
	struct sipe_media_call *call;
	gchar *with;
	gboolean initiator;
	gboolean no_ui;
	gboolean share;            /* screen sharing (VbSS): events go to the UI with n2 = 1 */
	gboolean share_active;
	gboolean meeting;          /* the screen of a meeting: we call its server, but only to look */
	gboolean accepted;
	gboolean ending;
	gboolean ended_emitted;
	gboolean muted;
	struct sfb_record *record;
	struct record_watch *record_watch;
	gchar *record_path;
	gboolean waits;            /* a direct call is still heard instead of this one */
	gchar *cname;
	GList *streams;            /* struct sipe_backend_media_stream* */
	gboolean camera, directing;   /* conference: we send video; the server is being told */
};

/* ------------------------------------------------------------------ */
/* globals: nice thread, stream registry                               */
/* ------------------------------------------------------------------ */

static GMainContext *nice_ctx;
static GHashTable *streams_by_uid;   /* sfb_queue only */
static guint next_uid = 1;

static gpointer nice_thread_main(SIPE_UNUSED_PARAMETER gpointer data)
{
	GMainLoop *loop = g_main_loop_new(nice_ctx, FALSE);
	g_main_context_push_thread_default(nice_ctx);
	g_main_loop_run(loop);
	return NULL;
}

static volatile gint64 nice_verbose_until;


/* libnice's own debug, filtered down to candidate gathering and relays
 * (TURN allocation), into sipe.log: connectivity checks would flood it. */
static void nice_log_cb(SIPE_UNUSED_PARAMETER const gchar *domain,
			SIPE_UNUSED_PARAMETER GLogLevelFlags level,
			const gchar *message, SIPE_UNUSED_PARAMETER gpointer data)
{
	static const char *keep[] = { "turn", "TURN", "relay", "Relay", "RELAY",
		"discovery", "Discovery", "alloc", "Alloc", "gathering", "Gathering",
		"fail", "Fail", "error", "Error", "timeout", "timed out", "Unable",
		"Could not", "could not", "local candidate", "srflx", "tcp", "TCP", NULL };
	/* why a working connection ends: always logged, whatever the count */
	static const char *always[] = { "HUP", "destroyed", "declaring failed", "FAILED",
		"consent", "refresh", "Refresh", "lifetime", "deallocate", "closed",
		"STATE-CHANGE", "pseudo Tcp", NULL };
	/* once per packet: would use up the budget within seconds of a transfer */
	static const char *noise[] = { "Packet received from a TURN socket",
		"inbound STUN packet", "agent_recv_message_unlocked",
		"component_io_cb: error receiving", "compact_output_message", NULL };
	static int lines = 0;
	if (!message) return;
	for (int i = 0; noise[i]; i++)
		if (strstr(message, noise[i])) return;
	for (int i = 0; always[i]; i++) {
		if (strstr(message, always[i])) {
			SIPE_DEBUG_INFO("nice: %s", message);
			return;
		}
	}
	if (lines > 20000) return;
	if (g_get_monotonic_time() < nice_verbose_until) {   /* ICE-TCP being debugged */
		lines++;
		SIPE_DEBUG_INFO("nice: %s", message);
		return;
	}
	for (int i = 0; keep[i]; i++) {
		if (strstr(message, keep[i])) {
			lines++;
			SIPE_DEBUG_INFO("nice: %s", message);
			return;
		}
	}
}

static void media_globals_init(void)
{
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		g_log_set_handler("libnice", G_LOG_LEVEL_MASK, nice_log_cb, NULL);
		nice_debug_enable(FALSE);
		nice_ctx = g_main_context_new();
		g_thread_unref(g_thread_new("sfb-nice", nice_thread_main, NULL));
		srtp_init();
		streams_by_uid = g_hash_table_new(g_direct_hash, g_direct_equal);
	});
}

struct nice_call { dispatch_block_t block; dispatch_semaphore_t done; };

static gboolean nice_call_cb(gpointer data)
{
	struct nice_call *nc = data;
	nc->block();
	dispatch_semaphore_signal(nc->done);
	return G_SOURCE_REMOVE;
}

/* Run block on the nice thread and wait. The nice thread never waits for
 * sfb_queue, so this cannot deadlock. */
static void on_nice_sync(dispatch_block_t block)
{
	struct nice_call nc = { block, dispatch_semaphore_create(0) };
	GSource *src = g_idle_source_new();
	g_source_set_callback(src, nice_call_cb, &nc, NULL);
	g_source_attach(src, nice_ctx);
	g_source_unref(src);
	dispatch_semaphore_wait(nc.done, DISPATCH_TIME_FOREVER);
	dispatch_release(nc.done);
}

/* log from any thread */
static void media_log(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void media_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	gchar *msg = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	dispatch_async(sfb_queue(), ^{
		SIPE_DEBUG_INFO("media: %s", msg);
		g_free(msg);
	});
}

/* the server of a conference is on the other side, not a person */
static gboolean in_conference(const struct sipe_backend_media *m)
{
	return m && m->with && strstr(m->with, ";opaque=app:conf:audio-video:") != NULL;
}

static struct sipe_backend_media_stream *stream_by_uid(guint uid)
{
	return streams_by_uid ? g_hash_table_lookup(streams_by_uid, GUINT_TO_POINTER(uid)) : NULL;
}

/* ------------------------------------------------------------------ */
/* UI events                                                           */
/* ------------------------------------------------------------------ */

/* what a recording needs to tell of its failure */
struct record_watch { sfb_client *client; struct sipe_media_call *call; gchar *path; };

static void record_watch_free(struct record_watch *w)
{
	g_free(w->path);
	g_free(w);
}

/* why: it could not go on, NULL = ended by the user or with the call */
static void record_end(struct sipe_backend_media *m, const gchar *why)
{
	if (!m->record) return;
	for (GList *l = m->streams; l; l = l->next) {
		struct sipe_backend_media_stream *s = l->data;
		if (!s->rtp) continue;
		g_mutex_lock(&s->rtp->lock);
		s->rtp->record = NULL;
		g_mutex_unlock(&s->rtp->lock);
	}
	if (!sfb_record_close(m->record) && !why) why = "The recording could not be written to the disk";
	m->record = NULL;
	struct record_watch *w = m->record_watch;
	m->record_watch = NULL;
	dispatch_async(sfb_queue(), ^{ record_watch_free(w); });   /* record_failed() may be waiting before it */
	SIPE_LOG_INFO("media: recording ended%s%s", why ? ": " : "", why ? why : "");
	sfb_emit(m->client, SFB_EV_CALL_RECORDING, m->record_path, why, NULL, NULL, 0, 0, m->call);
	g_clear_pointer(&m->record_path, g_free);
}

static void call_event(struct sipe_backend_media *m, sfb_call_state state, const gchar *msg)
{
	if (state == SFB_CALL_ENDED) record_end(m, NULL);   /* the file is whole before the call is gone */
	if (m->no_ui && !m->share) return;
	if (state == SFB_CALL_ENDED) {
		if (m->ended_emitted) return;
		m->ended_emitted = TRUE;
	}
	SIPE_DEBUG_INFO("media: call %s state %d%s%s", m->with ? m->with : "?", (int) state,
			msg ? ": " : "", msg ? msg : "");
	sfb_emit(m->client, SFB_EV_CALL, m->with, msg, NULL, NULL, state, m->share ? 1 : 0, m->call);
}

/* a sharing call: is it our screen? */
static gboolean shows_screen(const struct sipe_backend_media *m)
{
	return m->initiator && !m->meeting;
}

/* Our screen sharing (VbSS) is a media call with an applicationsharing line.
 * The presence code asks for the role: while we present, it publishes
 * "Presenting" (availability 9000, Do not disturb) for the call, and the
 * previous status comes back when the call ends. */
sipe_appshare_role sipe_appshare_get_role(struct sipe_media_call *call)
{
	struct sipe_backend_media *m = call ? call->backend_private : NULL;
	if (!m || !m->share) return SIPE_APPSHARE_ROLE_NONE;
	return shows_screen(m) ? SIPE_APPSHARE_ROLE_PRESENTER : SIPE_APPSHARE_ROLE_VIEWER;
}

#ifdef SFB_RDP
static gboolean has_video(const struct sipe_backend_media *m)
{
	for (GList *l = m->streams; l; l = l->next)
		if (((struct sipe_backend_media_stream *) l->data)->type == SIPE_MEDIA_VIDEO) return TRUE;
	return FALSE;
}
#endif

/* sharing call: active once accepted and the video stream has its pair */
static void maybe_share_active(struct sipe_backend_media *m)
{
	if (!m->share || m->share_active || !m->accepted) return;
	for (GList *l = m->streams; l; l = l->next) {
		struct sipe_backend_media_stream *s = l->data;
		gboolean carries = s->type == SIPE_MEDIA_VIDEO;
#ifdef SFB_RDP
		/* what we are shown can come over either line; ours goes over RDP to
		 * those who have declined the video */
		if ((!shows_screen(m) || !has_video(m)) &&
		    sipe_strequal(s->stream->id, "applicationsharing")) carries = TRUE;
#endif
		if (carries && s->selected[SIPE_COMPONENT_RTP]) {
			m->share_active = TRUE;
#ifdef SFB_RDP
			if (shows_screen(m) && s->type == SIPE_MEDIA_VIDEO) sfb_appshare_shown_as_video(m->call);
#endif
			call_event(m, SFB_CALL_ACTIVE, NULL);
			return;
		}
	}
}

#ifdef SFB_RDP
gboolean sfb_media_stream_failed(struct sipe_media_stream *stream)
{
	return !stream->backend_private || stream->backend_private->failed;
}

void sfb_media_share_check(struct sipe_media_call *call)
{
	if (call->backend_private) maybe_share_active(call->backend_private);
}

void sfb_media_watch_video(struct sipe_media_call *call)
{
	if (!call->backend_private) return;
	for (GList *l = call->backend_private->streams; l; l = l->next) {
		struct sipe_backend_media_stream *s = l->data;
		if (s->type != SIPE_MEDIA_VIDEO || !s->rtp) continue;
		g_mutex_lock(&s->rtp->lock);
		s->rtp->watched = TRUE;
		g_mutex_unlock(&s->rtp->lock);
	}
}
#endif

/* ------------------------------------------------------------------ */
/* RTP / SRTP                                                          */
/* ------------------------------------------------------------------ */

static void rtp_set_keys(struct rtp *r, const guchar *enc, const guchar *dec)
{
	srtp_policy_t p;

	g_mutex_lock(&r->lock);
	if (r->out) { srtp_dealloc(r->out); r->out = NULL; }
	if (r->in)  { srtp_dealloc(r->in);  r->in = NULL; }

	memset(&p, 0, sizeof p);
	srtp_crypto_policy_set_rtp_default(&p.rtp);    /* AES_CM_128_HMAC_SHA1_80 */
	srtp_crypto_policy_set_rtcp_default(&p.rtcp);
	p.window_size = 1024;

	p.ssrc.type = ssrc_any_outbound;
	p.key = (unsigned char *) enc;
	if (srtp_create(&r->out, &p) != srtp_err_status_ok) r->out = NULL;

	p.ssrc.type = ssrc_any_inbound;
	p.key = (unsigned char *) dec;
	if (srtp_create(&r->in, &p) != srtp_err_status_ok) r->in = NULL;
	gboolean ok = r->out && r->in;
	g_mutex_unlock(&r->lock);

	media_log("SRTP keys %s", ok ? "installed" : "REJECTED by libsrtp");
}

static void put32(guint8 *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* RTCP SR + SDES(CNAME), every 5 s. Called with r->lock held. */
/* The request for a screen ([MS-RTP] 2.2.12.2). The first one is what gives a
 * readable picture. SfB 16 in another network was seen to send nothing at all
 * after it, and to give up the video after 15 s: while nothing comes, ask in
 * another way. What worked stays in use. */
static void screen_request_write(struct rtp *r, guint8 *fci)
{
	static const struct { const char *name; guint until; } ask[] = {
		{ "as SfB asks",                      4 },
		{ "the same, in a packet of its own", 7 },
		{ "by the specification",             10 },
		{ "as for a camera",                  G_MAXUINT },
	};
	if (!r->rx_packets && !r->packets && r->reports >= ask[r->asked].until) {
		r->asked++;
		media_log("video: still nothing, asking in another way (%u): %s", r->asked, ask[r->asked].name);
	}
	if (r->asked < 3)
		sfb_core_msrtp_write_video_source_request_sized(fci, (guint8) r->pt, 1920, 1920, 1920 * 1280,
								r->asked ? 350000 : 4000000);
	else
		sfb_core_msrtp_write_video_source_request_sized(fci, (guint8) r->pt, 1280, 1280, 1280 * 720, 350000);
	if (!r->asked) return;
	put32(fci + 8, (r->asked + 1) << 16);    /* another request has another id */
	fci[13] |= 0x80;                         /* and wants a key frame */
	if (r->asked == 2) {
		guint8 *entry = fci + SIPE_MSRTP_VSR_HEADER_LEN;
		entry[3] = 0x0e;                 /* shorter side 540, 810 or 1080 */
		put32(entry + 12, 0x7ff);        /* any macroblock rate */
		put32(entry + 40, 0x187);        /* up to 15 frames per second */
	}
}

static void rtcp_send_report_locked(struct rtp *r)
{
	guint8 buf[512 + SRTP_MAX_TRAILER_LEN];
	gint64 now_us = g_get_real_time();
	uint64_t ntp_sec = (uint64_t) (now_us / 1000000) + 2208988800ULL;
	uint32_t ntp_frac = (uint32_t) (((uint64_t) (now_us % 1000000) << 32) / 1000000);
	size_t cl = r->cname ? MIN(strlen(r->cname), 200) : 0;
	int len, alone = 0;   /* where the part that goes separately begins */

	/* SR when we send, RR when we only receive; one report block about the
	 * peer's stream once it flows. Without it SfB has no idea how well its
	 * video arrives and stays at its lowest layer (640x360, ~40 kbit/s). */
	int rc = r->rr_init ? 1 : 0;
	if (r->packets) {
		buf[0] = 0x80 | rc; buf[1] = 200;
		put32(buf + 4, r->ssrc);
		put32(buf + 8, (uint32_t) ntp_sec);
		put32(buf + 12, ntp_frac);
		put32(buf + 16, r->ts);
		put32(buf + 20, r->packets);
		put32(buf + 24, r->octets);
		len = 28;
	} else {
		buf[0] = 0x80 | rc; buf[1] = 201;
		put32(buf + 4, r->ssrc);
		len = 8;
	}
	if (rc) {
		guint8 *rb = buf + len;
		guint32 ext_max = r->rr_cycles + r->rr_max_seq;
		guint32 expected = ext_max - r->rr_base_seq + 1;
		gint32 lost = (gint32) (expected - r->rr_received);
		if (lost < 0) lost = 0;
		if (lost > 0x7fffff) lost = 0x7fffff;
		guint32 exp_int = expected - r->rr_expected_prior;
		guint32 rec_int = r->rr_received - r->rr_received_prior;
		r->rr_expected_prior = expected; r->rr_received_prior = r->rr_received;
		gint32 lost_int = (gint32) (exp_int - rec_int);
		guint8 fraction = (exp_int == 0 || lost_int <= 0) ? 0 : (guint8) ((lost_int << 8) / exp_int);
		put32(rb, r->remote_ssrc);
		put32(rb + 4, (guint32) fraction << 24 | ((guint32) lost & 0xffffff));
		put32(rb + 8, ext_max);
		put32(rb + 12, (guint32) r->rr_jitter);
		put32(rb + 16, r->rr_lsr);
		guint32 dlsr = 0;
		if (r->rr_lsr_at) dlsr = (guint32) ((g_get_monotonic_time() - r->rr_lsr_at) * 65536 / 1000000);
		put32(rb + 20, r->rr_lsr ? dlsr : 0);
		len += 24;
	}
	buf[2] = 0; buf[3] = (guint8) (len / 4 - 1);

	/* SDES with one chunk: ssrc, CNAME item, END, pad to 32 bits */
	guint8 *s = buf + len;
	size_t chunk = 4 + 2 + cl + 1;
	chunk = (chunk + 3) & ~3u;
	memset(s, 0, 4 + chunk);
	s[0] = 0x81; s[1] = 202;
	s[2] = 0; s[3] = (guint8) (chunk / 4);
	put32(s + 4, r->ssrc);
	s[8] = 1; s[9] = (guint8) cl;
	if (cl) memcpy(s + 10, r->cname, cl);
	len += 4 + (int) chunk;

	if (r->video && r->pt) {
		/* [MS-RTP] Video Source Request: PSFB, FMT 15 (AFB), media ssrc "any" */
		guint8 *v = buf + len;
		int fci = SIPE_MSRTP_VSR_HEADER_LEN + SIPE_MSRTP_VSR_ENTRY_LEN;
		v[0] = 0x80 | 15; v[1] = 206;
		v[2] = 0; v[3] = (guint8) (2 + fci / 4);
		put32(v + 4, r->ssrc);
		put32(v + 8, SIPE_MSRTP_VSR_SOURCE_ANY);
		if (r->screen) {     /* screen: full HD, the text must stay readable */
			screen_request_write(r, v + 12);
			if (r->asked) alone = len;
		} else               /* camera: up to 720p */
			sfb_core_msrtp_write_video_source_request_sized(v + 12, (guint8) r->pt,
									1280, 1280, 1280 * 720, 1500000);
		len += 12 + fci;
	}

	if (alone) {
		/* [MS-RTP] 2.2.12 wants feedback as reduced-size RTCP (RFC 5506) */
		guint8 vsr[128 + SRTP_MAX_TRAILER_LEN];
		int n = len - alone;
		g_assert(n <= 128);
		memcpy(vsr, buf + alone, (size_t) n);
		len = alone;
		if (r->out ? srtp_protect_rtcp(r->out, vsr, &n) == srtp_err_status_ok : !r->require_encryption)
			nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTP, n, (const gchar *) vsr);
	}

	if (r->out) {
		if (srtp_protect_rtcp(r->out, buf, &len) != srtp_err_status_ok) return;
	} else if (r->require_encryption) {
		return;
	}
	nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTCP, len, (const gchar *) buf);
	if (r->mux) {   /* rtcp-mux offered: the peer may only listen on the RTP component */
		r->reports++;
		if (nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTP, len, (const gchar *) buf) != len)
			r->reports_failed++;
	}
}

/* ---------------- video: RFC 6184 + [MS-H264PF] ---------------- */

#define VIDEO_MAX_PAYLOAD 1200

/* caller holds r->lock */
static void video_send_packet_locked(struct rtp *r, const guint8 *payload, size_t plen,
				     gboolean marker, uint32_t ts)
{
	/* a key frame is 100+ packets: sent in one burst through the Edge relay
	 * they get dropped and the peer stays black. Spread them a little. */
	/* ~1.4k packets/s (~16 Mbit/s): a 180 KB key frame takes ~110 ms
	 * instead of a 20 ms burst that home uplinks and the relay drop. */
	++r->paced;
	g_usleep(700);
	guint8 buf[12 + VIDEO_MAX_PAYLOAD + SRTP_MAX_TRAILER_LEN];
	buf[0] = 0x80;
	buf[1] = (guint8) (r->pt & 0x7f) | (marker ? 0x80 : 0);
	buf[2] = r->seq >> 8; buf[3] = r->seq & 0xff;
	put32(buf + 4, ts);
	put32(buf + 8, r->ssrc);
	memcpy(buf + 12, payload, plen);
	int len = 12 + (int) plen;
	r->seq++;
	if (r->out && srtp_protect(r->out, buf, &len) != srtp_err_status_ok) return;
	nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTP, len, (const gchar *) buf);
	r->packets++;
	r->octets += (uint32_t) plen;
}

/* caller holds r->lock: one NAL as a single packet or FU-A fragments */
static void video_send_nal_locked(struct rtp *r, const guint8 *nal, size_t len,
				  gboolean last, uint32_t ts)
{
	if (len == 0) return;
	if (len <= VIDEO_MAX_PAYLOAD) {
		video_send_packet_locked(r, nal, len, last, ts);
		return;
	}
	guint8 frag[VIDEO_MAX_PAYLOAD];
	guint8 indicator = (nal[0] & 0xE0) | 28, type = nal[0] & 0x1F;
	size_t off = 1, chunk = VIDEO_MAX_PAYLOAD - 2;
	while (off < len) {
		size_t n = MIN(chunk, len - off);
		gboolean start = off == 1, end = off + n == len;
		frag[0] = indicator;
		frag[1] = (start ? 0x80 : 0) | (end ? 0x40 : 0) | type;
		memcpy(frag + 2, nal + off, n);
		video_send_packet_locked(r, frag, n + 2, last && end, ts);
		off += n;
	}
}

/* ---- SPS size (for the MS Stream Layout SEI) ---- */
struct bits { const guint8 *p; size_t n, i; };
static guint bit1(struct bits *b)
{
	if (b->i >= b->n * 8) return 0;
	guint v = (b->p[b->i / 8] >> (7 - b->i % 8)) & 1;
	b->i++;
	return v;
}
static guint bitsn(struct bits *b, int k) { guint v = 0; while (k--) v = v << 1 | bit1(b); return v; }
static guint ue(struct bits *b)
{
	int z = 0;
	while (!bit1(b) && z < 31) z++;
	return ((1u << z) - 1) + bitsn(b, z);
}
static gboolean sps_size(const guint8 *nal, size_t len, guint *w, guint *h)
{
	guint8 rbsp[256];
	size_t n = 0;
	for (size_t i = 1; i < len && n < sizeof rbsp; i++) {     /* skip NAL header, drop 0x000003 */
		if (i >= 3 && nal[i] == 3 && nal[i - 1] == 0 && nal[i - 2] == 0) continue;
		rbsp[n++] = nal[i];
	}
	struct bits b = { rbsp, n, 0 };
	guint profile = bitsn(&b, 8);
	bitsn(&b, 16);                       /* constraints, level */
	ue(&b);                              /* sps id */
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 ||
	    profile == 83 || profile == 86 || profile == 118 || profile == 128) {
		guint chroma = ue(&b);
		if (chroma == 3) bit1(&b);
		ue(&b); ue(&b); bit1(&b);
		if (bit1(&b)) return FALSE;  /* scaling matrices: not from VideoToolbox here */
	}
	ue(&b);                              /* log2_max_frame_num */
	guint poc = ue(&b);
	if (poc == 0) ue(&b);
	else if (poc == 1) return FALSE;
	ue(&b); bit1(&b);                    /* ref frames, gaps */
	guint wm = ue(&b) + 1, hm = ue(&b) + 1;
	guint frame_mbs_only = bit1(&b);
	if (!frame_mbs_only) bit1(&b);
	bit1(&b);                            /* direct_8x8 */
	guint cl = 0, cr = 0, ct = 0, cb = 0;
	if (bit1(&b)) { cl = ue(&b); cr = ue(&b); ct = ue(&b); cb = ue(&b); }
	*w = wm * 16 - 2 * (cl + cr);
	*h = (2 - frame_mbs_only) * hm * 16 - 2 * (2 - frame_mbs_only) * (ct + cb);
	return *w > 0 && *h > 0 && *w <= 8192 && *h <= 8192;
}

/* caller holds r->lock: one access unit (AVCC) as PACSI + NAL packets */
static void video_send_au_locked(struct rtp *r, const guint8 *au, size_t len, uint32_t ts)
{
	guint8 count = 0;
	for (size_t i = 0; i + 4 <= len; ) {
		uint32_t n = (uint32_t) au[i] << 24 | au[i + 1] << 16 | au[i + 2] << 8 | au[i + 3];
		if (n == 0 || i + 4 + n > len) break;
		count++;
		i += 4 + n;
	}
	r->ts = ts;
	for (size_t i = 0; i + 4 <= len; ) {
		uint32_t n = (uint32_t) au[i] << 24 | au[i + 1] << 16 | au[i + 2] << 8 | au[i + 3];
		if (n == 0 || i + 4 + n > len) break;
		guint w, h;
		if ((au[i + 4] & 0x1f) == 7 && sps_size(au + i + 4, n, &w, &h) &&
		    (w != r->lay_w || h != r->lay_h)) {
			r->lay_w = (guint16) w; r->lay_h = (guint16) h;
			media_log("video: layout %ux%u announced to the peer", w, h);
		}
		i += 4 + n;
	}
	/* bitrate and frame rate over the last few seconds */
	gint64 now = g_get_monotonic_time();
	if (!r->lay_t0 || now - r->lay_t0 > 5 * G_USEC_PER_SEC) {
		r->lay_t0 = now; r->lay_octets = 0; r->lay_frames = 0;
	}
	r->lay_octets += len; r->lay_frames++;
	double secs = MAX(1.0, (now - r->lay_t0) / (double) G_USEC_PER_SEC);
	guint32 rate = r->lay_frames < 8 ? 2000000 : (guint32) MIN(r->lay_octets * 8 / secs, 20000000.0);
	double fps = r->lay_frames < 8 ? 15 : r->lay_frames / secs;
	guint8 pacsi[128];
	gsize pl = r->lay_w
		? sfb_core_msrtp_write_video_scalability_info_sized(pacsi, count, r->lay_w, r->lay_h,
								    MAX(rate, 100000), fps)
		: sipe_core_msrtp_write_video_scalability_info(pacsi, count);
	video_send_packet_locked(r, pacsi + 4, pl - 4, FALSE, ts);   /* skip its length prefix */
	for (size_t i = 0; i + 4 <= len; ) {
		uint32_t n = (uint32_t) au[i] << 24 | au[i + 1] << 16 | au[i + 2] << 8 | au[i + 3];
		if (n == 0 || i + 4 + n > len) break;
		video_send_nal_locked(r, au + i + 4, n, i + 4 + n >= len, ts);
		i += 4 + n;
	}
}

/* caller holds r->lock: PLI to make the sender produce a key frame */
static void video_request_keyframe_locked(struct rtp *r)
{
	gint64 now = g_get_monotonic_time();
	if (!r->remote_ssrc || now - r->last_pli_us < 1000000) return;
	r->last_pli_us = now;
	guint8 buf[12 + SRTP_MAX_TRAILER_LEN];
	buf[0] = 0x80 | 1; buf[1] = 206; buf[2] = 0; buf[3] = 2;
	put32(buf + 4, r->ssrc);
	put32(buf + 8, r->remote_ssrc);
	int len = 12;
	if (r->out && srtp_protect_rtcp(r->out, buf, &len) != srtp_err_status_ok) return;
	nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTCP, len, (const gchar *) buf);
	if (r->mux) nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTP, len, (const gchar *) buf);
}

#ifdef SFB_RDP
/* a picture that can be shown without the ones before it */
static gboolean au_has_key_frame(const GByteArray *au)
{
	for (guint i = 0; i + 4 < au->len;) {
		guint32 len = (guint32) au->data[i] << 24 | au->data[i + 1] << 16 | au->data[i + 2] << 8 | au->data[i + 3];
		if ((au->data[i + 4] & 0x1f) == 5) return TRUE;
		if (len > au->len - i - 4) break;
		i += 4 + len;
	}
	return FALSE;
}
#endif

/* nice thread, r->lock held: hand a complete access unit to the app */
static gboolean sps_size(const guint8 *nal, size_t len, guint *w, guint *h);

static void video_flush_locked(struct rtp *r)
{
	if (r->au->len && !r->au_broken) {        /* what the peer sends us: size, rate */
		const guint8 *d = r->au->data;
		for (guint i = 0; i + 4 <= r->au->len; ) {
			guint32 n = (guint32) d[i] << 24 | d[i + 1] << 16 | d[i + 2] << 8 | d[i + 3];
			if (n == 0 || i + 4 + n > r->au->len) break;
			guint w, h;
			if ((d[i + 4] & 0x1f) == 7 && sps_size(d + i + 4, n, &w, &h) &&
			    (w != r->rx_w || h != r->rx_h)) {
				r->rx_w = (guint16) w; r->rx_h = (guint16) h;
				media_log("video: the peer sends %ux%u", w, h);
			}
			i += 4 + n;
		}
		gint64 now = g_get_monotonic_time();
		if (!r->rx_t0) r->rx_t0 = now;
		r->rx_octets += r->au->len; r->rx_frames++;
		if (now - r->rx_t0 >= 10 * G_USEC_PER_SEC) {
			double secs = (now - r->rx_t0) / (double) G_USEC_PER_SEC;
			media_log("video: receiving %ux%u, %.0f kbit/s, %.1f fps",
				  r->rx_w, r->rx_h, r->rx_octets * 8 / secs / 1000, r->rx_frames / secs);
			r->rx_t0 = now; r->rx_octets = 0; r->rx_frames = 0;
		}
	}
	if (r->au->len && !r->au_broken && r->fu_pos < 0 && r->client && r->client->video_cb) {
		r->client->video_cb(r->client->video_ctx, r->call, SFB_VIDEO_FRAME,
				    r->au->data, r->au->len, 0, 0);
#ifdef SFB_RDP
		if (r->watched && au_has_key_frame(r->au)) {
			sfb_client *c = r->client;
			struct sipe_media_call *call = r->call;
			r->watched = FALSE;
			dispatch_async(sfb_queue(), ^{
				if (g_list_find(c->calls, call) && call->backend_private) sfb_appshare_video_came(call);
			});
		} else if (r->watched) {
			video_request_keyframe_locked(r);   /* once a second at most */
		}
#endif
	} else if (r->au->len)
		video_request_keyframe_locked(r);
	g_byte_array_set_size(r->au, 0);
	r->au_broken = FALSE;
	r->fu_pos = -1;
}

static void au_append_nal(GByteArray *au, const guint8 *nal, size_t len)
{
	guint8 l[4];
	put32(l, (uint32_t) len);
	g_byte_array_append(au, l, 4);
	g_byte_array_append(au, nal, (guint) len);
}

static gboolean nal_wanted(guint8 type)
{
	/* drop PACSI (30) and SVC prefix/extension NALs (14, 20): AVC base layer only */
	return type != 30 && type != 14 && type != 20 && type != 0;
}

/* nice thread, r->lock held: one decrypted RTP packet of the video stream */
static void video_rx_locked(struct rtp *r, const guint8 *pkt, int off, int end)
{
	uint16_t seq = (uint16_t) (pkt[2] << 8 | pkt[3]);
	uint32_t ts = (uint32_t) pkt[4] << 24 | pkt[5] << 16 | pkt[6] << 8 | pkt[7];
	gboolean marker = (pkt[1] & 0x80) != 0;
	r->remote_ssrc = (uint32_t) pkt[8] << 24 | pkt[9] << 16 | pkt[10] << 8 | pkt[11];

	/* reception statistics (RFC 3550 A.1, A.8) */
	if (!r->rr_init) {
		r->rr_init = TRUE;
		r->rr_base_seq = seq; r->rr_max_seq = seq;
		r->rr_cycles = 0; r->rr_received = 0;
		r->rr_expected_prior = 0; r->rr_received_prior = 0;
		r->rr_jitter = 0; r->rr_last_transit = 0;
	} else if ((guint16) (seq - r->rr_max_seq) < 3000) {
		if (seq < r->rr_max_seq) r->rr_cycles += 65536;
		r->rr_max_seq = seq;
	}
	r->rr_received++;
	{
		gint64 arrival = g_get_monotonic_time() * 90 / 1000;   /* 90 kHz */
		gint64 transit = arrival - (gint64) ts;
		if (r->rr_last_transit) {
			gint64 d = transit - r->rr_last_transit;
			if (d < 0) d = -d;
			if (d < 90000 * 10) r->rr_jitter += ((double) d - r->rr_jitter) / 16.0;
		}
		r->rr_last_transit = transit;
	}

	if (r->au->len && ts != r->au_ts) video_flush_locked(r);   /* lost the marker */
	if (r->have_seq && seq != (uint16_t) (r->last_seq + 1)) r->au_broken = TRUE;
	r->have_seq = TRUE;
	r->last_seq = seq;
	r->au_ts = ts;

	const guint8 *p = pkt + off;
	int plen = end - off;
	guint8 type = p[0] & 0x1F;
	if (type >= 1 && type <= 23) {
		if (nal_wanted(type)) au_append_nal(r->au, p, (size_t) plen);
	} else if (type == 24) {                       /* STAP-A */
		int i = 1;
		while (i + 2 <= plen) {
			int n = p[i] << 8 | p[i + 1];
			i += 2;
			if (n == 0 || i + n > plen) { r->au_broken = TRUE; break; }
			if (nal_wanted(p[i] & 0x1F)) au_append_nal(r->au, p + i, (size_t) n);
			i += n;
		}
	} else if (type == 28 && plen > 2) {           /* FU-A */
		gboolean start = p[1] & 0x80, stop = p[1] & 0x40;
		guint8 hdr = (p[0] & 0xE0) | (p[1] & 0x1F);
		if (start) {
			if (r->fu_pos >= 0) r->au_broken = TRUE;
			r->fu_pos = (gint) r->au->len;
			guint8 zero[4] = { 0 };
			g_byte_array_append(r->au, zero, 4);
			g_byte_array_append(r->au, &hdr, 1);
		} else if (r->fu_pos < 0) {
			r->au_broken = TRUE;
		}
		if (r->fu_pos >= 0) {
			g_byte_array_append(r->au, p + 2, (guint) (plen - 2));
			if (stop) {
				put32(r->au->data + r->fu_pos, (uint32_t) (r->au->len - r->fu_pos - 4));
				if (!nal_wanted(hdr & 0x1F)) g_byte_array_set_size(r->au, (guint) r->fu_pos);
				r->fu_pos = -1;
			}
		}
	} else if (type != 30) {
		r->au_broken = TRUE;                       /* STAP-B, MTAP, FU-B: not used by SfB */
	}
	if (marker) video_flush_locked(r);
}

/* nice thread, r->lock held: RTCP feedback for a video stream */
static void video_rtcp_locked(struct rtp *r, const guint8 *b, int n)
{
	int i = 0;
	while (i + 4 <= n) {
		int plen = 4 * ((b[i + 2] << 8 | b[i + 3]) + 1);
		if (i + plen > n) break;
		int fmt = b[i] & 0x1F, pt = b[i + 1];
		if (pt == 200 && plen >= 28) {               /* the peer's SR: for LSR/DLSR in our RR */
			r->rr_lsr = (guint32) b[i + 10] << 24 | b[i + 11] << 16 | b[i + 12] << 8 | b[i + 13];
			r->rr_lsr_at = g_get_monotonic_time();
			r->peer_sent = (guint32) b[i + 20] << 24 | b[i + 21] << 16 | b[i + 22] << 8 | b[i + 23];
		}
		if ((pt == 200 || pt == 201) && fmt > 0) {   /* SR / RR: how much of our video arrives */
			int off = i + (pt == 200 ? 28 : 8);
			if (off + 24 <= i + plen) {
				guint8 frac = b[off + 4];
				guint32 cum = (guint32) (b[off + 5] << 16 | b[off + 6] << 8 | b[off + 7]);
				gint64 now = g_get_monotonic_time();
				if (now - r->last_loss_log_us > 5000000 && (frac || cum != r->last_cum_lost)) {
					r->last_loss_log_us = now;
					media_log("video: peer reports %u%% lost lately, %u packets lost in all (we sent %u)",
						  frac * 100 / 256, cum, r->paced);
				}
				r->last_cum_lost = cum;
			}
		}
		unsigned mw = 0, mh = 0;
		gboolean want = FALSE, key = TRUE;
		if (pt == 206 && (fmt == 1 || fmt == 4)) {        /* PLI, FIR */
			want = TRUE;
		} else if (pt == 206 && fmt == 15 && plen >= 12 + SIPE_MSRTP_VSR_HEADER_LEN + 8) {
			const guint8 *fci = b + i + 12;
			if ((fci[0] << 8 | fci[1]) == 1) {        /* AFB type 1: VSR */
				const guint8 *e = fci + SIPE_MSRTP_VSR_HEADER_LEN;
				if (r->fb_count == 0) {     /* the peer's first VSR, whole: how SfB asks */
					gsize n = plen - 12;
					GString *hx = g_string_new(NULL);
					for (gsize k = 0; k < n && k < 160; k++)
						g_string_append_printf(hx, "%02x%s", fci[k], k % 4 == 3 ? " " : "");
					media_log("video: VSR raw (%u bytes): %s", (unsigned) n, hx->str);
					g_string_free(hx, TRUE);
				}
				mw = (unsigned) (e[4] << 8 | e[5]);
				mh = (unsigned) (e[6] << 8 | e[7]);
				want = TRUE;
				/* Lync repeats its VSR every few hundred ms; only the
				 * Keyframe bit asks for a new I-frame. Answering each one
				 * with a key frame left nothing of the bitrate for detail. */
				key = (fci[13] & 0x80) != 0 || r->fb_count == 0;
			}
		}
		if (want && key) {
			/* at most one I-frame a second, whatever the peer keeps asking */
			gint64 now = g_get_monotonic_time();
			if (r->last_key_req_us && now - r->last_key_req_us < 1000000) key = FALSE;
			else r->last_key_req_us = now;
		}
		if (want) {
			r->fb_count++;
			if (key || r->fb_count <= 3 || r->fb_count % 50 == 0)
				media_log("video: %s from the peer (#%u) max %ux%u%s",
					  pt == 206 && fmt == 15 ? "VSR" : fmt == 4 ? "FIR" : "PLI",
					  r->fb_count, mw, mh, key ? ", key frame" : "");
		}
		if (want && r->client && r->client->video_cb)
			r->client->video_cb(r->client->video_ctx, r->call,
					    key ? SFB_VIDEO_KEYFRAME_REQUEST : SFB_VIDEO_SIZE_LIMIT,
					    NULL, 0, mw, mh);
		i += plen;
	}
}

/* audio-send queue: one 20 ms frame of captured PCM (8 or 16 kHz) */
static void rtp_capture_cb(void *ctx, const int16_t *pcm, size_t samples)
{
	struct rtp *r = ctx;
	guint8 buf[12 + SFB_AUDIO_MAX_FRAME + SRTP_MAX_TRAILER_LEN];
	int16_t conv[SFB_AUDIO_MAX_FRAME];
	size_t payload;

	if (samples != 160 && samples != 320) return;

	g_mutex_lock(&r->lock);
	if (r->law == LAW_NONE || r->held || (r->require_encryption && !r->out)) {
		g_mutex_unlock(&r->lock);
		return;
	}

	sfb_record_feed(r->record, SFB_RECORD_US, pcm, samples, (unsigned) samples * 50);

	buf[0] = 0x80;
	buf[1] = (guint8) (r->pt & 0x7f) | (r->packets == 0 ? 0x80 : 0); /* marker on first */
	buf[2] = r->seq >> 8; buf[3] = r->seq & 0xff;
	put32(buf + 4, r->ts);
	put32(buf + 8, r->ssrc);

	if (r->law == LAW_G722) {
		if (samples == 160) { upsample(&r->up_last, pcm, 160, conv); pcm = conv; samples = 320; }
		payload = sfb_g722_encode(&r->g722_enc, buf + 12, pcm, samples);   /* 160 bytes */
	} else {
		if (samples == 320) { downsample(pcm, 320, conv); pcm = conv; samples = 160; }
		for (size_t i = 0; i < samples; i++)
			buf[12 + i] = r->law == LAW_ULAW ? sfb_g711_ulaw_encode(pcm[i])
							 : sfb_g711_alaw_encode(pcm[i]);
		payload = samples;
	}
	int len = 12 + (int) payload;

	if (!r->out || srtp_protect(r->out, buf, &len) == srtp_err_status_ok) {
		const gint sent = nice_agent_send(r->agent, r->sid, SIPE_COMPONENT_RTP, len, (const gchar *) buf);
#ifdef SFB_QT_MEDIA
		if (r->packets == 0) {
			dispatch_async(sfb_queue(), ^{
				SIPE_LOG_INFO("media: first audio RTP send result %d (packet %d bytes)", sent, len);
			});
		}
#else
		(void) sent;
#endif
		r->packets++;
		r->octets += (uint32_t) payload;
	}
	r->seq++;
	r->ts += 160;   /* 20 ms at the 8000 Hz RTP clock of G.711 and G.722 */

	if (++r->frames % 250 == 1)   /* first frame, then every 5 s */
		rtcp_send_report_locked(r);
	g_mutex_unlock(&r->lock);
}

static gboolean media_alive(sfb_client *c, struct sipe_media_call *call);

/* r->lock held */
static void speaker_tell_locked(struct rtp *r, guint32 source)
{
	r->speaker = source;
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_client *c = r->client;
	struct sipe_media_call *call = r->call;
	int video = r->video ? 1 : 0;
	dispatch_async(sfb_queue(), ^{
		if (media_alive(c, call) && call->backend_private)
			sfb_emit(c, SFB_EV_CALL_SPEAKER, NULL, NULL, NULL, NULL, video, source, call);
	});
#endif
}

/* nothing comes in a silence: the last one who spoke does not speak for ever */
static void speaker_watch(guint uid)
{
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1 * NSEC_PER_SEC), sfb_queue(), ^{
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || !s->rtp) return;
		g_mutex_lock(&s->rtp->lock);
		if (s->rtp->speaker && g_get_monotonic_time() - s->rtp->speaker_at > 3 * G_USEC_PER_SEC)
			speaker_tell_locked(s->rtp, 0);
		gboolean again = s->rtp->speaker_watched = s->rtp->speaker != 0;
		g_mutex_unlock(&s->rtp->lock);
		if (again) speaker_watch(uid);
	});
}

/* nice thread, r->lock held: a decrypted packet of a conference */
static void speaker_rx_locked(struct rtp *r, const guint8 *pkt, int n)
{
	guint32 source = 0;
	if ((pkt[0] & 0x0f) && n >= 16)
		source = (guint32) pkt[12] << 24 | pkt[13] << 16 | pkt[14] << 8 | pkt[15];
	if (source == 0xffffffff) source = 0;   /* SOURCE_NONE */
	if (r->video && !source) return;
	r->speaker_at = g_get_monotonic_time();
	if (source == r->speaker) return;
	if (!r->speaker) media_log("%s: the first source from the conference: %u", r->video ? "video" : "audio", source);
	speaker_tell_locked(r, source);
	if (!r->video && source && !r->speaker_watched) {
		guint uid = r->uid;
		r->speaker_watched = TRUE;
		dispatch_async(sfb_queue(), ^{ speaker_watch(uid); });
	}
}

/* nice thread: packet received on component 1 or 2 */
static void rtp_recv_cb(SIPE_UNUSED_PARAMETER NiceAgent *agent,
			SIPE_UNUSED_PARAMETER guint sid, guint component,
			guint len, gchar *data, gpointer user_data)
{
	struct rtp *r = user_data;
	guint8 buf[2048];
	int n = (int) len;

	if (len < 12 || len > sizeof buf) return;
	/* not RTP/RTCP v2: stray STUN that libnice hands up in OC2007R2 mode */
	if (((guint8) data[0] & 0xC0) != 0x80) return;
	memcpy(buf, data, len);

	gboolean is_rtcp = component == SIPE_COMPONENT_RTCP ||
			   (buf[1] >= 192 && buf[1] <= 223);   /* rtcp-mux */

	g_mutex_lock(&r->lock);
	r->rx_any++;
	if (r->in) {
		srtp_err_status_t st = is_rtcp ? srtp_unprotect_rtcp(r->in, buf, &n)
					       : srtp_unprotect(r->in, buf, &n);
		if (st != srtp_err_status_ok) {
			if (r->rx_dropped++ % 500 == 0)
				media_log("SRTP unprotect failed (%d) comp %u len %u pt %u, %llu dropped",
					  st, component, len, buf[1],
					  (unsigned long long) r->rx_dropped);
			g_mutex_unlock(&r->lock);
			return;
		}
	} else if (r->require_encryption) {
		g_mutex_unlock(&r->lock);
		return;
	}
	if (is_rtcp) {
		if (r->screen && !r->rx_packets && r->rx_rtcp < 4) {   /* what comes instead of a picture */
			GString *types = g_string_new(NULL);
			for (int i = 0; i + 4 <= n; i += 4 * ((buf[i + 2] << 8 | buf[i + 3]) + 1))
				g_string_append_printf(types, " %u/%u", buf[i + 1], buf[i] & 0x1f);
			media_log("video: RTCP from the peer before the picture:%s", types->str);
			g_string_free(types, TRUE);
		}
		r->rx_rtcp++;
		if (r->video) video_rtcp_locked(r, buf, n);
		g_mutex_unlock(&r->lock);
		return;
	}
	if ((buf[0] >> 6) != 2) { g_mutex_unlock(&r->lock); return; }

	int pt = buf[1] & 0x7f;
	int off = 12 + 4 * (buf[0] & 0x0f);
	if (r->mixed) speaker_rx_locked(r, buf, n);
	if (buf[0] & 0x10) {                       /* header extension */
		if (n < off + 4) { g_mutex_unlock(&r->lock); return; }
		off += 4 + 4 * ((buf[off + 2] << 8) | buf[off + 3]);
	}
	int end = n;
	if (buf[0] & 0x20) end -= buf[n - 1];      /* padding */
	if (end <= off) { g_mutex_unlock(&r->lock); return; }

	if (r->video) {
		if (r->rx_packets++ == 0)
			media_log("first video packet received: pt %d, request %u", pt, r->asked);
		if (!r->held) video_rx_locked(r, buf, off, end);
		g_mutex_unlock(&r->lock);
		return;
	}

	int16_t pcm[4096], conv[4096];
	int samples = end - off;
	if (samples > 2048) { g_mutex_unlock(&r->lock); return; }
	if (pt == 0 || pt == 8) {
		for (int i = 0; i < samples; i++)
			pcm[i] = pt == 0 ? sfb_g711_ulaw_decode(buf[off + i])
					 : sfb_g711_alaw_decode(buf[off + i]);
		if (!r->held) sfb_record_feed(r->record, SFB_RECORD_THEM, pcm, (size_t) samples, 8000);
		if (!r->held && r->audio) {
			if (r->audio_rate == 16000) {
				upsample(&r->up_last, pcm, (size_t) samples, conv);
				sfb_audio_play(r->audio, conv, 2 * (size_t) samples);
			} else {
				sfb_audio_play(r->audio, pcm, (size_t) samples);
			}
		}
	} else if (pt == 9) {
		size_t n = sfb_g722_decode(&r->g722_dec, pcm, buf + off, (size_t) samples);
		if (!r->held) sfb_record_feed(r->record, SFB_RECORD_THEM, pcm, n, 16000);
		if (!r->held && r->audio) {
			if (r->audio_rate == 16000) {
				sfb_audio_play(r->audio, pcm, n);
			} else {
				downsample(pcm, n, conv);
				sfb_audio_play(r->audio, conv, n / 2);
			}
		}
	}
	if (r->rx_packets++ == 0) {
#ifdef SFB_QT_MEDIA
		dispatch_async(sfb_queue(), ^{
			SIPE_LOG_INFO("media: first RTP packet received: pt %d, %d bytes payload", pt, samples);
		});
#else
		media_log("first RTP packet received: pt %d, %d bytes payload", pt, samples);
#endif
	}
	g_mutex_unlock(&r->lock);
}

static struct rtp *rtp_new(NiceAgent *agent, guint sid, uint32_t ssrc, const gchar *cname)
{
	struct rtp *r = g_new0(struct rtp, 1);
	g_mutex_init(&r->lock);
	r->agent = g_object_ref(agent);
	r->sid = sid;
	r->ssrc = ssrc;
	r->seq = (uint16_t) arc4random();
	r->ts = arc4random();
	r->cname = g_strdup(cname);
	sfb_g722_init(&r->g722_enc);
	sfb_g722_init(&r->g722_dec);
	r->au = g_byte_array_new();
	r->fu_pos = -1;
	r->ts_base = arc4random();
	return r;
}

/* nice thread only (no receive callback can run concurrently) */
static void rtp_free_on_nice(struct rtp *r)
{
	if (r->out) srtp_dealloc(r->out);
	if (r->in) srtp_dealloc(r->in);
	g_free(r->xpending);
	g_object_unref(r->agent);
	g_free(r->cname);
	if (r->au) g_byte_array_unref(r->au);
	g_mutex_clear(&r->lock);
	g_free(r);
}

/* ------------------------------------------------------------------ */
/* data channel (file transfer)                                        */
/* ------------------------------------------------------------------ */

static void data_pump(guint uid);

/* nice thread: one framed (RFC 4571) packet from the ICE-TCP connection */
static void data_recv_cb(NiceAgent *agent,
			 SIPE_UNUSED_PARAMETER guint sid, SIPE_UNUSED_PARAMETER guint component,
			 guint len, gchar *data, gpointer user_data)
{
	struct rtp *r = user_data;
	struct rxbuf *rx = r->rx;
	const guint8 *b = (const guint8 *) data;
	guint uid = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(agent), "sfb-uid"));

	/* In OC2007R2 mode libnice hands late ICE checks up as data. */
	if (len >= 20 && (b[0] & 0xC0) == 0 &&
	    b[4] == 0x21 && b[5] == 0x12 && b[6] == 0xA4 && b[7] == 0x42 &&
	    20u + ((guint) b[2] << 8 | b[3]) == len)
		return;
	if (len < 12 || (b[0] & 0xC0) != 0x80) {
		GString *hx = g_string_new(NULL);
		for (guint k = 0; k < len && k < 64; k++) g_string_append_printf(hx, "%02x", b[k]);
		media_log("data: dropped %u bytes that are not RTP: %s", len, hx->str);
		g_string_free(hx, TRUE);
		return;
	}

	guint8 *buf = g_malloc(len + SRTP_MAX_TRAILER_LEN);
	memcpy(buf, data, len);
	int n = (int) len;
	gboolean is_rtcp = buf[1] >= 192 && buf[1] <= 223;

	g_mutex_lock(&r->lock);
	if (r->in) {
		srtp_err_status_t st = is_rtcp ? srtp_unprotect_rtcp(r->in, buf, &n)
					       : srtp_unprotect(r->in, buf, &n);
		if (st != srtp_err_status_ok) {
			if (r->rx_dropped++ % 100 == 0)
				media_log("data: SRTP unprotect failed (%d), len %u, %llu dropped",
					  st, len, (unsigned long long) r->rx_dropped);
			g_mutex_unlock(&r->lock);
			g_free(buf);
			return;
		}
	} else if (r->require_encryption) {
		g_mutex_unlock(&r->lock);
		g_free(buf);
		return;
	}
	g_mutex_unlock(&r->lock);

	if (!is_rtcp) {
		int off = 12 + 4 * (buf[0] & 0x0f);
		if ((buf[0] & 0x10) && n >= off + 4)
			off += 4 + 4 * ((buf[off + 2] << 8) | buf[off + 3]);
		int end = n;
		if ((buf[0] & 0x20) && n > 0) end -= buf[n - 1];
		if (end > off) {
			g_mutex_lock(&rx->lock);
			g_byte_array_append(rx->data, buf + off, (guint) (end - off));
			g_mutex_unlock(&rx->lock);
			if (r->rx_packets++ == 0)
				media_log("data: first x-data packet, pt %d, %d bytes", buf[1] & 0x7f, end - off);
			dispatch_async(sfb_queue(), ^{ data_pump(uid); });
		}
	}
	g_free(buf);
}

static gsize rx_len(struct rxbuf *rx)
{
	g_mutex_lock(&rx->lock);
	gsize n = rx->data->len;
	g_mutex_unlock(&rx->lock);
	return n;
}

/* Feed buffered bytes to the core until it stops consuming them. The core
 * may end the call from inside, so the stream is looked up every round. */
static void data_pump(guint uid)
{
	for (int round = 0; round < 1024; round++) {
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || !s->rx || !s->stream->read_cb) return;
		gsize before = rx_len(s->rx);
		if (before == 0 && round > 0) return;
		sipe_core_media_stream_readable(s->stream);
		s = stream_by_uid(uid);
		if (!s || rx_len(s->rx) == before) return;
	}
	/* still more: yield to other work and continue */
	dispatch_async(sfb_queue(), ^{ data_pump(uid); });
}

static gboolean xdata_flush_locked(struct sipe_backend_media_stream *s);

static void on_reliable_writable(SIPE_UNUSED_PARAMETER NiceAgent *agent,
				 SIPE_UNUSED_PARAMETER guint sid,
				 SIPE_UNUSED_PARAMETER guint component, gpointer data)
{
	guint uid = GPOINTER_TO_UINT(data);
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || !s->reliable || !s->rtp) return;
		g_mutex_lock(&s->rtp->lock);
		gboolean clear = xdata_flush_locked(s);
		g_mutex_unlock(&s->rtp->lock);
		if (clear) sipe_core_media_stream_writable(s->stream, TRUE);
	});
}

static struct sipe_media_stream *data_stream_for_ft(sfb_client *c, struct sipe_file_transfer *ft)
{
	for (GList *l = c ? c->calls : NULL; l; l = l->next) {
		struct sipe_media_stream *st = sipe_core_media_get_stream_by_id(l->data, "data");
		if (st && sipe_media_stream_get_data(st) == (gpointer) ft)
			return st;
	}
	return NULL;
}

void sfb_media_ft_pump(sfb_client *c, struct sipe_file_transfer *ft)
{
	struct sipe_media_stream *st = data_stream_for_ft(c, ft);
	if (st && st->backend_private) data_pump(st->backend_private->uid);
}

void sfb_media_ft_hangup(sfb_client *c, struct sipe_file_transfer *ft)
{
	struct sipe_media_stream *st = data_stream_for_ft(c, ft);
	if (st && st->call->backend_private)
		sipe_backend_media_hangup(st->call->backend_private, TRUE);
}

/* ------------------------------------------------------------------ */
/* call lifecycle helpers                                              */
/* ------------------------------------------------------------------ */

static void media_end(struct sipe_backend_media *m);

static gboolean media_alive(sfb_client *c, struct sipe_media_call *call)
{
	return c && call && g_list_find(c->calls, call) != NULL;
}

static void maybe_signal_initialized(struct sipe_backend_media_stream *s)
{
	struct sipe_media_call *call = s->media->call;
	if (s->gathered && !s->initialized_fired && call->stream_initialized_cb) {
		s->initialized_fired = TRUE;
		call->stream_initialized_cb(call, s->stream);
	}
}

static void maybe_start_audio(struct sipe_backend_media_stream *s)
{
	struct sipe_backend_media *m = s->media;
	const char *err = NULL;

	if (s->type != SIPE_MEDIA_AUDIO || s->audio_started || !m->accepted || m->waits ||
	    !s->selected[SIPE_COMPONENT_RTP] || s->rtp->law == LAW_NONE)
		return;

	s->audio_started = TRUE;
	unsigned rate = s->rtp->law == LAW_G722 ? 16000 : 8000;
	struct sfb_audio *a = sfb_audio_start(rate, rtp_capture_cb, s->rtp, &err);
	if (!a) {
		SIPE_DEBUG_ERROR("media: audio device failed: %s", err);
		call_event(m, SFB_CALL_ERROR, err);
		return;
	}
	sfb_audio_set_muted(a, m->muted);
	g_mutex_lock(&s->rtp->lock);
	s->rtp->audio = a;
	s->rtp->audio_rate = rate;
	s->rtp->record = m->record;   /* the audio line can be made anew in a call */
	g_mutex_unlock(&s->rtp->lock);
	SIPE_LOG_INFO("media: audio started, pt %d, %u Hz", s->rtp->pt, rate);
	call_event(m, SFB_CALL_ACTIVE, NULL);
}

/* ------------------------------------------------------------------ */
/* libnice signals (nice thread) -> sfb_queue                          */
/* ------------------------------------------------------------------ */

static void on_gathering_done(SIPE_UNUSED_PARAMETER NiceAgent *agent,
			      SIPE_UNUSED_PARAMETER guint sid, gpointer data)
{
	guint uid = GPOINTER_TO_UINT(data);
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || s->gathered) return;
		SIPE_DEBUG_INFO("media: candidates gathered for stream %s", s->stream->id);
		s->gathered = TRUE;
		maybe_signal_initialized(s);
	});
}

static void on_selected_pair(SIPE_UNUSED_PARAMETER NiceAgent *agent,
			     SIPE_UNUSED_PARAMETER guint sid, guint component,
			     gchar *lfound, gchar *rfound, gpointer data)
{
	guint uid = GPOINTER_TO_UINT(data);
	media_log("selected pair component %u: %s <-> %s", component, lfound, rfound);
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || component > 2) return;
		s->selected[component] = TRUE;
		sfb_client *c = s->media->client;
		struct sipe_media_call *call = s->media->call;
		sipe_core_media_stream_candidate_pair_established(s->stream);
		/* the core may have ended the call in the callback */
		if (!media_alive(c, call) || stream_by_uid(uid) != s) return;
		maybe_start_audio(s);
		maybe_share_active(s->media);
	});
}

static void connection_failed(struct sipe_backend_media *m)
{
	sfb_client *c = m->client;
	struct sipe_media_call *call = m->call;
	gchar *msg = g_strdup("Could not set up the media connection (ICE)");
	call_event(m, SFB_CALL_ERROR, msg);
	if (call->error_cb) call->error_cb(call, msg);
	g_free(msg);
	if (media_alive(c, call))
		sipe_backend_media_hangup(m, TRUE);
}

static void on_component_state(SIPE_UNUSED_PARAMETER NiceAgent *agent,
			       SIPE_UNUSED_PARAMETER guint sid, guint component,
			       guint state, gpointer data)
{
	guint uid = GPOINTER_TO_UINT(data);
	media_log("component %u state %s", component, nice_component_state_to_string(state));
	if (state == NICE_COMPONENT_STATE_READY) {
		dispatch_async(sfb_queue(), ^{
			struct sipe_backend_media_stream *s = stream_by_uid(uid);
			if (!s || !s->reliable || s->writable_signalled) return;
			s->writable_signalled = TRUE;
			sipe_core_media_stream_writable(s->stream, TRUE);
		});
		return;
	}
	if (state != NICE_COMPONENT_STATE_FAILED) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_backend_media_stream *s = stream_by_uid(uid);
		if (!s || s->failed) return;
		/* rtcp-mux: the peer need not check the RTCP component at all */
		if (component == SIPE_COMPONENT_RTCP && s->rtp && s->rtp->mux) return;
		s->failed = TRUE;
		struct sipe_backend_media *m = s->media;
		/* VbSS: the picture goes over the video line; the RDP line is only
		 * negotiated and drained. It is ICE-TCP, which libnice cannot relay,
		 * so between home and office it never connects: keep the call. */
		if (sipe_strequal(s->stream->id, "applicationsharing")) {
			for (GList *l = m->streams; l; l = l->next) {
				struct sipe_backend_media_stream *o = l->data;
				if (o != s && o->type == SIPE_MEDIA_VIDEO && !o->failed) {
					media_log("applicationsharing (RDP) line failed, the video line carries the screen: call kept");
					sfb_core_media_stream_give_up(s->stream);
					return;
				}
			}
		}
#ifdef SFB_RDP
		/* and the other way round: the screen we are shown can come over RDP */
		if (m->share && !shows_screen(m) && s->type == SIPE_MEDIA_VIDEO) {
			for (GList *l = m->streams; l; l = l->next) {
				struct sipe_backend_media_stream *o = l->data;
				if (sipe_strequal(o->stream->id, "applicationsharing") && !o->failed) {
					media_log("video line failed, RDP can carry the screen: call kept");
					sfb_core_media_stream_give_up(s->stream);
					return;
				}
			}
		}
#endif
		/* The other side has closed a line that worked: most likely it hangs up,
		 * and its BYE takes longer, by way of the server. */
		if (s->reliable && component <= 2 && s->selected[component])
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), sfb_queue(), ^{
				struct sipe_backend_media_stream *late = stream_by_uid(uid);
				if (late) connection_failed(late->media);
			});
		else
			connection_failed(m);
	});
}

/* ------------------------------------------------------------------ */
/* media (call) API                                                    */
/* ------------------------------------------------------------------ */

struct sipe_backend_media *sipe_backend_media_new(struct sipe_core_public *sipe_public,
						  struct sipe_media_call *call,
						  const gchar *participant,
						  SipeMediaCallFlags flags)
{
	media_globals_init();

	struct sipe_backend_media *m = g_new0(struct sipe_backend_media, 1);
	m->client = sfb_client_of(sipe_public);
	m->call = call;
	m->with = g_strdup(participant);
	m->initiator = (flags & SIPE_MEDIA_CALL_INITIATOR) != 0;
	m->no_ui = (flags & SIPE_MEDIA_CALL_NO_UI) != 0;
	m->client->calls = g_list_append(m->client->calls, call);

	call_event(m, m->initiator ? SFB_CALL_OUTGOING : SFB_CALL_INCOMING, NULL);
	return m;
}

void sipe_backend_media_free(struct sipe_backend_media *m)
{
	if (!m) return;
	m->client->calls = g_list_remove(m->client->calls, m->call);
	call_event(m, SFB_CALL_ENDED, NULL);
#ifdef SFB_RDP
	if (m->meeting) sfb_appshare_meeting_ended(m->client, m->call, FALSE);
#endif
	g_free(m->with);
	g_free(m->cname);
	g_free(m);
}

void sipe_backend_media_set_cname(struct sipe_backend_media *m, gchar *cname)
{
	if (!m) return;
	g_free(m->cname);
	m->cname = g_strdup(cname);
}

/* Synchronous like purple_media_end(): may free the call. */
static void media_end(struct sipe_backend_media *m)
{
	if (m->ending) return;
	m->ending = TRUE;

	struct sipe_media_call *call = m->call;
	call_event(m, SFB_CALL_ENDED, NULL);

	while (m->streams) {
		struct sipe_backend_media_stream *s = m->streams->data;
		sipe_core_media_stream_end(s->stream);   /* -> stream_free, unlinks */
	}
	if (call->media_end_cb)
		call->media_end_cb(call);                /* frees call and m */
}

#ifdef SFB_RDP
/* again: the user has agreed already */
void sfb_media_meeting_offer(struct sipe_media_call *call, gboolean again)
{
	struct sipe_backend_media *m = call->backend_private;
	m->share = m->meeting = TRUE;
	call_event(m, SFB_CALL_INCOMING, again ? "again" : NULL);
	if (!again) return;
	call_event(m, SFB_CALL_CONNECTING, NULL);
	sfb_appshare_meeting_join(call);
}

void sfb_media_meeting_drop(struct sipe_media_call *call)
{
	struct sipe_backend_media *m = call->backend_private;
	if (m->streams) sipe_backend_media_hangup(m, TRUE);
	else media_end(m);   /* nothing was sent: there is nobody to tell */
}
#endif

static void apply_deferred_candidates(struct sipe_backend_media_stream *s);

void sipe_backend_media_accept(struct sipe_backend_media *m, gboolean local)
{
	if (!m || m->ending) return;
	/* The core comes here after every re-INVITE of ours too, such as the one for
	 * the camera: a call that goes on is not connecting again. */
	gboolean first = !m->accepted;
	m->accepted = TRUE;
	if (first && !m->meeting) call_event(m, SFB_CALL_CONNECTING, NULL);   /* told when the user agreed */
	for (GList *l = m->streams; l; l = l->next)
		apply_deferred_candidates(l->data);

	sfb_client *c = m->client;
	struct sipe_media_call *call = m->call;
	if (call->call_accept_cb)
		call->call_accept_cb(call, local);
	if (!media_alive(c, call)) return;

	for (GList *l = m->streams; l; l = l->next)
		maybe_start_audio(l->data);
	maybe_share_active(m);
}

void sipe_backend_media_hangup(struct sipe_backend_media *m, gboolean local)
{
	SIPE_DEBUG_INFO("media: hangup (%s)", local ? "local" : "remote");
	if (!m || m->ending) return;
	struct sipe_media_call *call = m->call;
	if (call->call_hangup_cb)
		call->call_hangup_cb(call, local);
	media_end(m);
}

void sipe_backend_media_reject(struct sipe_backend_media *m, gboolean local)
{
	if (!m || m->ending) return;
	struct sipe_media_call *call = m->call;
	if (call->call_reject_cb)
		call->call_reject_cb(call, local);
	media_end(m);
}

gboolean sipe_backend_media_accepted(struct sipe_backend_media *m)
{
	return m && m->accepted;
}

gboolean sipe_backend_media_is_initiator(struct sipe_media_call *call,
					 SIPE_UNUSED_PARAMETER struct sipe_media_stream *stream)
{
	return call && call->backend_private && call->backend_private->initiator;
}

/* The other side offers this stream, though it was made to be offered by us. */
void sfb_backend_media_answers(struct sipe_media_call *call, struct sipe_media_stream *stream)
{
	if (!call || !call->backend_private) return;
	call->backend_private->initiator = FALSE;
	struct sipe_backend_media_stream *s = stream ? stream->backend_private : NULL;
	NiceAgent *agent = s ? s->agent : NULL;
	if (agent) on_nice_sync(^{ g_object_set(agent, "controlling-mode", FALSE, NULL); });
}

SipeEncryptionPolicy sipe_backend_media_get_encryption_policy(SIPE_UNUSED_PARAMETER struct sipe_core_public *sipe_public)
{
	return SIPE_ENCRYPTION_POLICY_OBEY_SERVER;
}

/* ------------------------------------------------------------------ */
/* relays                                                              */
/* ------------------------------------------------------------------ */

static void relay_free(gpointer p)
{
	struct relay *r = p;
	g_free(r->ip);
	g_free(r->username);
	g_free(r->password);
	g_free(r);
}

static void relay_add(GPtrArray *a, const gchar *ip, guint port, NiceRelayType type,
		      const gchar *user, const gchar *pass)
{
	struct relay *r = g_new0(struct relay, 1);
	r->ip = g_strdup(ip);
	r->port = port;
	r->type = type;
	r->username = g_strdup(user);
	r->password = g_strdup(pass);
	g_ptr_array_add(a, r);
}

struct sipe_backend_media_relays *sipe_backend_media_relays_convert(GSList *media_relays,
								    gchar *username,
								    gchar *password)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(relay_free);
	for (; media_relays; media_relays = media_relays->next) {
		struct sipe_media_relay *relay = media_relays->data;
		if (!relay->hostname) continue;   /* not resolved */
		if (relay->udp_port)
			relay_add(a, relay->hostname, relay->udp_port, NICE_RELAY_TYPE_TURN_UDP,
				  username, password);
		/* The A/V Edge speaks MS-TURN over TCP inside a pseudo-TLS handshake
		 * on any TCP port, not only 443: plain TCP on 444 was closed at once.
		 * libnice's TURN_TLS under OC2007R2 is exactly that pseudo-TLS. */
		if (relay->tcp_port)
			relay_add(a, relay->hostname, relay->tcp_port, NICE_RELAY_TYPE_TURN_TLS,
				  username, password);
	}
	return (struct sipe_backend_media_relays *) a;
}

void sipe_backend_media_relays_free(struct sipe_backend_media_relays *media_relays)
{
	if (media_relays) g_ptr_array_unref((GPtrArray *) media_relays);
}

/* ------------------------------------------------------------------ */
/* streams                                                             */
/* ------------------------------------------------------------------ */

struct sipe_backend_media_stream *sipe_backend_media_add_stream(struct sipe_media_stream *stream,
								SipeMediaType type,
								SipeIceVersion ice_version,
								gboolean initiator,
								struct sipe_backend_media_relays *media_relays,
								guint min_port, guint max_port)
{
	struct sipe_backend_media *m = stream->call->backend_private;

	gboolean reliable = type == SIPE_MEDIA_APPLICATION &&
		(sipe_strequal(stream->id, "data") || sipe_strequal(stream->id, "applicationsharing"));
	if (type != SIPE_MEDIA_AUDIO && type != SIPE_MEDIA_VIDEO && !reliable) {
		SIPE_DEBUG_INFO("media: %s stream not supported yet", stream->id);
		return NULL;
	}
	if (ice_version == SIPE_ICE_NO_ICE) {
		SIPE_DEBUG_INFO_NOFORMAT("media: calls without ICE are not supported");
		return NULL;
	}

	struct sipe_backend_media_stream *s = g_new0(struct sipe_backend_media_stream, 1);
	s->uid = next_uid++;
	s->stream = stream;
	s->media = m;
	s->type = type;
	s->reliable = reliable;
	s->n_comp = reliable ? 1 : 2;
	guint n_comp = s->n_comp;

	GPtrArray *relays = (GPtrArray *) media_relays;
	NiceCompatibility compat = ice_version == SIPE_ICE_DRAFT_6 ?
		NICE_COMPATIBILITY_OC2007 : NICE_COMPATIBILITY_OC2007R2;
	guint uid = s->uid;
	__block NiceAgent *agent = NULL;
	__block guint sid = 0;

	on_nice_sync(^{
		agent = reliable ? nice_agent_new_full(nice_ctx, compat, NICE_AGENT_OPTION_RELIABLE)
				 : nice_agent_new(nice_ctx, compat);
		GObjectClass *klass = G_OBJECT_GET_CLASS(agent);
		g_object_set(agent, "controlling-mode", initiator, NULL);
		/* audio: UDP only; data: TCP only (MS file transfer runs over ICE-TCP) */
		if (g_object_class_find_property(klass, "ice-tcp"))
			g_object_set(agent, "ice-tcp", reliable, NULL);
		if (reliable && g_object_class_find_property(klass, "ice-udp"))
			g_object_set(agent, "ice-udp", FALSE, NULL);
		/* the peer's Edge relay lets our SYN in only some seconds after the
		 * answer (once the peer has given our address permission): a TCP
		 * check must wait for the connect instead of giving up after 2 s */
		if (reliable && g_object_class_find_property(klass, "stun-reliable-timeout"))
			g_object_set(agent, "stun-reliable-timeout", 3000, NULL); /* direct TCP to a home peer never answers; the relay pair succeeds in ~0.3 s but regular nomination waits for the slower checks */
		g_object_set_data(G_OBJECT(agent), "sfb-uid", GUINT_TO_POINTER(uid));
		if (g_object_class_find_property(klass, "upnp"))
			g_object_set(agent, "upnp", FALSE, NULL);

		sid = nice_agent_add_stream(agent, n_comp);
		for (guint comp = 1; comp <= n_comp; comp++) {
			if (min_port)
				nice_agent_set_port_range(agent, sid, comp, min_port,
							  max_port ? max_port : min_port + 1000);
			/* ICE-TCP (files, RDP) through the Edge: libnice allocates over a
			 * TCP TURN connection (pseudo-TLS on the Edge's TCP port) and then
			 * offers TCP-ACT/TCP-PASS relay candidates, as the official client
			 * does. A UDP TURN server is no use to a TCP stream. */
			for (guint i = 0; relays && i < relays->len; i++) {
				struct relay *r = g_ptr_array_index(relays, i);
				if (reliable && r->type == NICE_RELAY_TYPE_TURN_UDP) continue;
				nice_agent_set_relay_info(agent, sid, comp, r->ip, r->port,
							  r->username, r->password, r->type);
			}
		}
		g_signal_connect(agent, "candidate-gathering-done",
				 G_CALLBACK(on_gathering_done), GUINT_TO_POINTER(uid));
		g_signal_connect(agent, "new-selected-pair",
				 G_CALLBACK(on_selected_pair), GUINT_TO_POINTER(uid));
		g_signal_connect(agent, "component-state-changed",
				 G_CALLBACK(on_component_state), GUINT_TO_POINTER(uid));
		g_signal_connect(agent, "reliable-transport-writable",
				 G_CALLBACK(on_reliable_writable), GUINT_TO_POINTER(uid));
	});
	if (!sid) {
		on_nice_sync(^{ g_object_unref(agent); });
		g_free(s);
		return NULL;
	}

	s->agent = agent;
	s->sid = sid;
	uint32_t ssrc = stream->ssrc_range ? stream->ssrc_range->begin : arc4random();
	s->rtp = rtp_new(agent, sid, ssrc, m->cname);
	struct rtp *r = s->rtp;
	struct rxbuf *rx = NULL;
	if (reliable) {
		rx = g_new0(struct rxbuf, 1);
		g_mutex_init(&rx->lock);
		rx->data = g_byte_array_new();
		s->rx = rx;
		r->rx = rx;
		r->pt = 127;   /* x-data, replaced by the peer's id in set_remote_codecs */
	}
	if (sipe_strequal(stream->id, "applicationsharing") && !m->share) {
		m->share = TRUE;   /* announce now: the call was created with NO_UI */
		call_event(m, m->initiator ? SFB_CALL_OUTGOING : SFB_CALL_INCOMING, NULL);
	}
	if (type == SIPE_MEDIA_VIDEO) {
		r->video = TRUE;
		r->mux = m->share;
		r->screen = m->share;
		r->call = stream->call;
		r->client = m->client;
	}
	if ((type == SIPE_MEDIA_AUDIO || type == SIPE_MEDIA_VIDEO) && in_conference(m) && !m->share) {
		r->mixed = TRUE;
		r->uid = uid;
		r->call = stream->call;
		r->client = m->client;
	}

	g_hash_table_insert(streams_by_uid, GUINT_TO_POINTER(uid), s);
	m->streams = g_list_append(m->streams, s);

	__block gboolean ok = FALSE;
	on_nice_sync(^{
		for (guint comp = 1; comp <= n_comp; comp++) {
			if (rx) nice_agent_attach_recv(agent, sid, comp, nice_ctx, data_recv_cb, r);
			else    nice_agent_attach_recv(agent, sid, comp, nice_ctx, rtp_recv_cb, r);
		}
		if (rx) nice_verbose_until = g_get_monotonic_time() + 40 * G_USEC_PER_SEC;
		ok = nice_agent_gather_candidates(agent, sid);
	});
	SIPE_DEBUG_INFO("media: stream %s: ICE %s %s, %u relay(s), ports %u-%u, gather %s",
			stream->id, compat == NICE_COMPATIBILITY_OC2007R2 ? "OC2007R2" : "OC2007",
			reliable ? "TCP/reliable" : "UDP",
			relays ? relays->len : 0, min_port, max_port, ok ? "started" : "FAILED");
	if (!ok) {
		/* core frees the stream with sipe_backend_media_stream_free on NULL */
		m->streams = g_list_remove(m->streams, s);
		sipe_backend_media_stream_free(s);
		return NULL;
	}
	return s;
}

void sipe_backend_media_stream_free(struct sipe_backend_media_stream *s)
{
	if (!s) return;
	struct sipe_backend_media *m = s->media;

	g_hash_table_remove(streams_by_uid, GUINT_TO_POINTER(s->uid));
	if (m) m->streams = g_list_remove(m->streams, s);

	if (s->video_timer) {
		dispatch_source_cancel(s->video_timer);
		dispatch_release(s->video_timer);
		s->video_timer = NULL;
	}
	if (s->video_announced && m && m->call)
		sfb_emit(m->client, SFB_EV_CALL_VIDEO, NULL, NULL, NULL, NULL, 0, 0, m->call);
	else if (s->type == SIPE_MEDIA_VIDEO && m && m->call && !m->share && !m->ending) {
		/* offered and not taken; when the whole call ends there is nothing to say */
		sfb_client *c = m->client;
		struct sipe_media_call *call = m->call;
		dispatch_async(sfb_queue(), ^{
			if (!media_alive(c, call) || !call->backend_private) return;
			struct sipe_backend_media *mm = call->backend_private;
			if (mm->ending || !mm->streams) return;
			SIPE_DEBUG_INFO_NOFORMAT("media: the other side did not take the video");
			sfb_emit(c, SFB_EV_CALL_VIDEO, NULL, NULL, NULL, NULL, 0, 1, call);
		});
	}
	gboolean follow = FALSE;
#ifdef SFB_RDP
	follow = m && m->share && !shows_screen(m);   /* the RDP line can take over */
	if (follow && s->type == SIPE_MEDIA_VIDEO && !m->ending) {
		/* asked every second since the line connected, which may itself take some of the 15 */
		gboolean silent = s->rtp && !s->rtp->rx_packets && s->rtp->reports >= 6;
		if (silent) media_log("video: nothing has come, asked %u times", s->rtp->reports);
		sfb_client *c = m->client;
		struct sipe_media_call *call = m->call;
		dispatch_async(sfb_queue(), ^{
			if (!media_alive(c, call) || !call->backend_private) return;
			struct sipe_backend_media *mm = call->backend_private;
			if (mm->ending || !mm->streams) return;
			if (silent) sfb_appshare_video_silent(call);
			sfb_appshare_follow(call);
		});
	}
#endif
	gboolean declined = !follow && m && m->share && s->type == SIPE_MEDIA_VIDEO && !m->ending;
#ifndef SFB_RDP
	if (declined && m->share_active) declined = FALSE;
#endif
	if (declined) {
		/* the peer declined the picture (VbSS) and kept only RDP: serve that, and
		 * where we cannot end it instead of leaving the viewer with an empty window */
		sfb_client *c = m->client;
		struct sipe_media_call *call = m->call;
		const char *why = m->initiator ? "The other person does not accept video screen sharing (RDP only)"
					       : "The other person shares the screen only over RDP";
		dispatch_async(sfb_queue(), ^{
			/* a whole-call teardown frees the call first: then nothing to say */
			if (!media_alive(c, call) || !call->backend_private) return;
			struct sipe_backend_media *mm = call->backend_private;
			if (mm->ending || !mm->streams) return;
#ifdef SFB_RDP
			if (shows_screen(mm) && sfb_appshare_show_over_rdp(call)) {
				maybe_share_active(mm);
				return;
			}
			if (mm->share_active) return;
#endif
			SIPE_DEBUG_INFO_NOFORMAT("appshare: peer declined the VbSS video line, ending");
			call_event(mm, SFB_CALL_ERROR, why);
			sipe_backend_media_hangup(mm, TRUE);
		});
	}

	if (s->rtp) {
		g_mutex_lock(&s->rtp->lock);
		struct sfb_audio *a = s->rtp->audio;
		s->rtp->audio = NULL;
		s->rtp->record = NULL;
		g_mutex_unlock(&s->rtp->lock);
		if (sfb_audio_underruns(a)) media_log("audio: %u playback underruns (late or lost packets)", sfb_audio_underruns(a));
		sfb_audio_stop(a);   /* drains the send queue */
	}

	NiceAgent *agent = s->agent;
	guint sid = s->sid;
	guint n_comp = s->n_comp;
	struct rtp *r = s->rtp;
	struct rxbuf *rx = s->rx;
	if (agent) {
		on_nice_sync(^{
			for (guint comp = 1; comp <= n_comp; comp++)
				nice_agent_attach_recv(agent, sid, comp, nice_ctx, NULL, NULL);
			if (rx) {
				g_byte_array_unref(rx->data);
				g_mutex_clear(&rx->lock);
				g_free(rx);
			}
			g_signal_handlers_disconnect_matched(agent, G_SIGNAL_MATCH_DATA, 0, 0,
							     NULL, NULL, GUINT_TO_POINTER(s->uid));
			nice_agent_remove_stream(agent, sid);
			if (r) rtp_free_on_nice(r);
			nice_agent_close_async(agent, NULL, NULL);
			g_object_unref(agent);
		});
	}
	g_list_free_full(s->remote_codecs, (GDestroyNotify) sipe_backend_codec_free);
	for (guint comp = 0; comp < 3; comp++)
		g_slist_free_full(s->deferred[comp], (GDestroyNotify) nice_candidate_free);
	g_free(s->deferred_user);
	g_free(s->deferred_pass);
	g_free(s);

	/* last stream gone (e.g. ended by the core): end the call later */
	if (m && !m->streams && !m->ending) {
		sfb_client *c = m->client;
		struct sipe_media_call *call = m->call;
		dispatch_async(sfb_queue(), ^{
			if (media_alive(c, call) && !call->backend_private->streams)
				sipe_backend_media_hangup(call->backend_private, TRUE);
		});
	}
}

void sipe_backend_media_stream_end(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
				   struct sipe_media_stream *stream)
{
	sipe_core_media_stream_end(stream);
}

gboolean sipe_backend_stream_initialized(struct sipe_media_call *call,
					 struct sipe_media_stream *stream)
{
	g_return_val_if_fail(call && stream, FALSE);
	return stream->backend_private && stream->backend_private->gathered;
}

void sipe_backend_media_set_encryption_keys(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
					    struct sipe_media_stream *stream,
					    const guchar *encryption_key,
					    const guchar *decryption_key)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (s && s->rtp && encryption_key && decryption_key)
		rtp_set_keys(s->rtp, encryption_key, decryption_key);
}

void sipe_backend_media_set_require_encryption(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
					       struct sipe_media_stream *stream,
					       const gboolean require_encryption)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s || !s->rtp) return;
	g_mutex_lock(&s->rtp->lock);
	s->rtp->require_encryption = require_encryption;
	g_mutex_unlock(&s->rtp->lock);
}

static void stream_set_hold(struct sipe_media_call *call, struct sipe_media_stream *stream,
			    gboolean local, gboolean state)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s) return;
	if (local) s->local_hold = state; else s->remote_hold = state;
	if (s->rtp) {
		g_mutex_lock(&s->rtp->lock);
		s->rtp->held = s->local_hold || s->remote_hold;
		g_mutex_unlock(&s->rtp->lock);
	}
	if (call->call_hold_cb)
		call->call_hold_cb(call, local, state);
}

void sipe_backend_stream_hold(struct sipe_media_call *call, struct sipe_media_stream *stream,
			      gboolean local)
{
	stream_set_hold(call, stream, local, TRUE);
}

void sipe_backend_stream_unhold(struct sipe_media_call *call, struct sipe_media_stream *stream,
				gboolean local)
{
	stream_set_hold(call, stream, local, FALSE);
}

gboolean sipe_backend_stream_is_held(struct sipe_media_stream *stream)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	return s && (s->local_hold || s->remote_hold);
}

/* data channel: bytes buffered from libnice */
gssize sipe_backend_media_stream_read(struct sipe_media_stream *stream,
				      guint8 *buffer, gsize len)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s || !s->rx) return -1;
	g_mutex_lock(&s->rx->lock);
	gsize n = MIN(len, s->rx->data->len);
	memcpy(buffer, s->rx->data->data, n);
	g_byte_array_remove_range(s->rx->data, 0, (guint) n);
	g_mutex_unlock(&s->rx->lock);
	return (gssize) n;
}

/* Sends the x-data packet libnice refused last time. TRUE when nothing is
 * left waiting. Called with r->lock held. */
static gboolean xdata_flush_locked(struct sipe_backend_media_stream *s)
{
	struct rtp *r = s->rtp;
	if (!r->xpending) return TRUE;
	if (nice_agent_send(s->agent, s->sid, 1, (guint) r->xpending_len,
			    (const gchar *) r->xpending) <= 0)
		return FALSE;
	g_clear_pointer(&r->xpending, g_free);
	r->xpending_len = 0;
	return TRUE;
}

/* Packs the bytes into x-data RTP packets (SRTP when keyed), one framed
 * message each. Returns bytes accepted; the core queues the rest until
 * libnice signals reliable-transport-writable. */
gssize sipe_backend_media_stream_write(struct sipe_media_stream *stream,
				       guint8 *buffer, gsize len)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s || !s->reliable) return -1;
	struct rtp *r = s->rtp;
	guint8 pkt[12 + XDATA_MAX_PAYLOAD + SRTP_MAX_TRAILER_LEN];
	gsize off = 0;

	g_mutex_lock(&r->lock);
	if (r->require_encryption && !r->out) {
		g_mutex_unlock(&r->lock);
		return 0;   /* keys not there yet: core keeps it queued */
	}
	if (!xdata_flush_locked(s)) {
		g_mutex_unlock(&r->lock);
		sipe_core_media_stream_writable(stream, FALSE);
		return 0;
	}
	while (off < len) {
		gsize chunk = MIN(len - off, XDATA_MAX_PAYLOAD);
		uint32_t ts = (uint32_t) (g_get_monotonic_time() * 9 / 100);   /* 90 kHz */
		pkt[0] = 0x80;
		pkt[1] = (guint8) (r->pt & 0x7f);
		pkt[2] = r->seq >> 8; pkt[3] = r->seq & 0xff;
		put32(pkt + 4, ts);
		put32(pkt + 8, r->ssrc);
		memcpy(pkt + 12, buffer + off, chunk);
		int n = 12 + (int) chunk;
		r->seq++;
		if (r->out && srtp_protect(r->out, pkt, &n) != srtp_err_status_ok) {
			g_mutex_unlock(&r->lock);
			SIPE_DEBUG_ERROR_NOFORMAT("data: srtp_protect failed");
			return -1;
		}
		off += chunk;
		r->packets++;
		r->octets += (uint32_t) chunk;
		gint sent = nice_agent_send(s->agent, s->sid, 1, (guint) n, (const gchar *) pkt);
		if (sent <= 0) {
			/* would block: this packet waits in xpending (its bytes count
			 * as taken), the rest stays with the core, and the core stops
			 * reading the file until libnice signals
			 * reliable-transport-writable. Without this the core went on
			 * queueing the whole file in memory. */
			r->xpending = g_memdup2(pkt, (guint) n);
			r->xpending_len = n;
			g_mutex_unlock(&r->lock);
			sipe_core_media_stream_writable(stream, FALSE);
			return (gssize) off;
		}
	}
	g_mutex_unlock(&r->lock);
	return (gssize) off;
}

/* ------------------------------------------------------------------ */
/* codecs                                                              */
/* ------------------------------------------------------------------ */

struct sipe_backend_codec *sipe_backend_codec_new(int id, const char *name, SipeMediaType type,
						  guint clock_rate, guint channels)
{
	struct sipe_backend_codec *c = g_new0(struct sipe_backend_codec, 1);
	c->id = id;
	c->name = g_strdup(name);
	c->type = type;
	c->clock_rate = clock_rate;
	c->channels = channels;
	return c;
}

static void nameval_free(gpointer p)
{
	struct sipnameval *nv = p;
	g_free(nv->name);
	g_free(nv->value);
	g_free(nv);
}

void sipe_backend_codec_free(struct sipe_backend_codec *c)
{
	if (!c) return;
	g_free(c->name);
	g_list_free_full(c->params, nameval_free);
	g_free(c);
}

int sipe_backend_codec_get_id(struct sipe_backend_codec *c) { return c->id; }
gchar *sipe_backend_codec_get_name(struct sipe_backend_codec *c) { return g_strdup(c->name); }
guint sipe_backend_codec_get_clock_rate(struct sipe_backend_codec *c) { return c->clock_rate; }

void sipe_backend_codec_add_optional_parameter(struct sipe_backend_codec *c,
					       const gchar *name, const gchar *value)
{
	struct sipnameval *nv = g_new0(struct sipnameval, 1);
	nv->name = g_strdup(name);
	nv->value = g_strdup(value);
	c->params = g_list_append(c->params, nv);
}

GList *sipe_backend_codec_get_optional_parameters(struct sipe_backend_codec *c)
{
	return c->params;
}

static int codec_law(const struct sipe_backend_codec *c)
{
	if (c->clock_rate != 8000 || c->channels > 1) return LAW_NONE;
	if (g_ascii_strcasecmp(c->name, "G722") == 0) return LAW_G722;
	if (g_ascii_strcasecmp(c->name, "PCMU") == 0) return LAW_ULAW;
	if (g_ascii_strcasecmp(c->name, "PCMA") == 0) return LAW_ALAW;
	return LAW_NONE;
}

static struct sipe_backend_codec *codec_copy(const struct sipe_backend_codec *c)
{
	struct sipe_backend_codec *n = sipe_backend_codec_new(c->id, c->name, c->type,
							      c->clock_rate, c->channels);
	for (GList *l = c->params; l; l = l->next) {
		struct sipnameval *nv = l->data;
		sipe_backend_codec_add_optional_parameter(n, nv->name, nv->value);
	}
	return n;
}

static void video_tell_camera(struct sipe_backend_media_stream *s)
{
	struct sipe_backend_media *m = s->media;
	if (!s->video_announced || !m || !m->call || m->share || s->silent_told == s->remote_silent) return;
	s->silent_told = s->remote_silent;
	SIPE_DEBUG_INFO("media: video: the camera of the other side is %s", s->remote_silent ? "off" : "on");
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(m->client, SFB_EV_CALL_CAMERA, NULL, NULL, NULL, NULL, !s->remote_silent, 0, m->call);
#endif
}

void sfb_backend_media_remote_sends(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
				    struct sipe_media_stream *stream, gboolean sends)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s || s->type != SIPE_MEDIA_VIDEO) return;
	s->remote_silent = !sends;
	video_tell_camera(s);
}

/* sfb_queue: video codec known — announce it and start RTCP/VSR reports */
static void video_start(struct sipe_backend_media_stream *s)
{
	struct sipe_backend_media *m = s->media;
	if (!s->video_announced) {
		s->video_announced = TRUE;
		sfb_emit(m->client, SFB_EV_CALL_VIDEO, m->with, NULL, NULL, NULL, 1, 0, m->call);
		video_tell_camera(s);
	}
	if (s->video_timer) return;
	guint uid = s->uid;
	s->video_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, sfb_queue());
	dispatch_source_set_timer(s->video_timer, dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_MSEC),
				  1 * NSEC_PER_SEC, 100 * NSEC_PER_MSEC);
	dispatch_source_set_event_handler(s->video_timer, ^{
		struct sipe_backend_media_stream *v = stream_by_uid(uid);
		if (!v || !v->selected[SIPE_COMPONENT_RTP]) return;
		g_mutex_lock(&v->rtp->lock);
		struct rtp *vr = v->rtp;
		if (!vr->held) rtcp_send_report_locked(vr);
		/* SfB gives up the video of a screen after 15 s and goes over to RDP */
		if (vr->screen && !vr->packets && !vr->rx_packets && (vr->reports == 3 || vr->reports == 12))
			media_log("video: nothing to show yet; requests sent %u (failed %u), "
				  "received %u (RTCP %u, bad SRTP %llu), the peer says it sent %u", vr->reports,
				  vr->reports_failed, vr->rx_any, vr->rx_rtcp,
				  (unsigned long long) vr->rx_dropped, vr->peer_sent);
		g_mutex_unlock(&v->rtp->lock);
	});
	dispatch_resume(s->video_timer);
}

void sfb_video_set_sink(sfb_client *c, sfb_video_cb cb, void *ctx)
{
	if (!c) return;
	c->video_cb = cb;
	c->video_ctx = ctx;
}

void sfb_video_send(sfb_client *c, void *call, const uint8_t *avcc, size_t len, uint32_t ts90k)
{
	if (!c || !call || !avcc || len < 5) return;
	guint8 *copy = g_memdup2(avcc, len);
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!media_alive(c, mc) || !mc->backend_private) { g_free(copy); return; }
		struct sipe_backend_media *m = mc->backend_private;
		for (GList *l = m->streams; l; l = l->next) {
			struct sipe_backend_media_stream *s = l->data;
			if (s->type != SIPE_MEDIA_VIDEO || !s->selected[SIPE_COMPONENT_RTP] || !m->accepted) continue;
			struct rtp *r = s->rtp;
			g_mutex_lock(&r->lock);
			if (r->pt && !r->held && !(r->require_encryption && !r->out)) {
				video_send_au_locked(r, copy, len, r->ts_base + ts90k);
				if (r->frames++ == 0) media_log("first video frame sent: %zu bytes", len);
			}
			g_mutex_unlock(&r->lock);
		}
		g_free(copy);
	});
}

void sfb_video_request_keyframe(sfb_client *c, void *call)
{
	if (!c || !call) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!media_alive(c, mc) || !mc->backend_private) return;
#ifdef SFB_RDP
		sfb_appshare_refresh(mc);
#endif
		for (GList *l = ((struct sipe_backend_media *) mc->backend_private)->streams; l; l = l->next) {
			struct sipe_backend_media_stream *s = l->data;
			if (s->type != SIPE_MEDIA_VIDEO) continue;
			g_mutex_lock(&s->rtp->lock);
			video_request_keyframe_locked(s->rtp);
			g_mutex_unlock(&s->rtp->lock);
		}
	});
}

gboolean sipe_backend_set_remote_codecs(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
					struct sipe_media_stream *stream,
					GList *codecs)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	if (!s) return FALSE;

	if (s->reliable) {
		/* x-data: take the peer's payload type */
		g_list_free_full(s->remote_codecs, (GDestroyNotify) sipe_backend_codec_free);
		s->remote_codecs = NULL;
		for (GList *l = codecs; l; l = l->next) {
			struct sipe_backend_codec *c = l->data;
			s->remote_codecs = g_list_append(s->remote_codecs, codec_copy(c));
			if (g_ascii_strcasecmp(c->name, "x-data") == 0) {
				g_mutex_lock(&s->rtp->lock);
				s->rtp->pt = c->id;
				g_mutex_unlock(&s->rtp->lock);
			}
		}
		return TRUE;
	}

	if (s->type == SIPE_MEDIA_VIDEO) {
		struct sipe_backend_codec *h264 = NULL;
		for (GList *l = codecs; l && !h264; l = l->next) {
			struct sipe_backend_codec *c = l->data;
			if (g_ascii_strcasecmp(c->name, "X-H264UC") == 0 || g_ascii_strcasecmp(c->name, "H264") == 0)
				h264 = c;
		}
		if (!h264) {
			SIPE_DEBUG_INFO_NOFORMAT("media: peer offers no H.264 video");
			return FALSE;
		}
		g_list_free_full(s->remote_codecs, (GDestroyNotify) sipe_backend_codec_free);
		s->remote_codecs = g_list_append(NULL, codec_copy(h264));
		g_mutex_lock(&s->rtp->lock);
		s->rtp->pt = h264->id;
		g_mutex_unlock(&s->rtp->lock);
		SIPE_DEBUG_INFO("media: video %s (pt %d)", h264->name, h264->id);
		video_start(s);
		return TRUE;
	}

	/* G.722 (wideband) first when the peer has it, then G.711 in peer order */
	GList *negotiated = NULL;
	for (GList *l = codecs; l; l = l->next)
		if (codec_law(l->data) == LAW_G722)
			negotiated = g_list_append(negotiated, codec_copy(l->data));
	for (GList *l = codecs; l; l = l->next)
		if (codec_law(l->data) != LAW_NONE && codec_law(l->data) != LAW_G722)
			negotiated = g_list_append(negotiated, codec_copy(l->data));

	if (!negotiated) {
		SIPE_DEBUG_ERROR_NOFORMAT("media: peer offers neither G.722 nor G.711");
		return FALSE;
	}
	g_list_free_full(s->remote_codecs, (GDestroyNotify) sipe_backend_codec_free);
	s->remote_codecs = negotiated;

	struct sipe_backend_codec *first = negotiated->data;
	g_mutex_lock(&s->rtp->lock);
	s->rtp->pt = first->id;
	s->rtp->law = codec_law(first);
	g_mutex_unlock(&s->rtp->lock);
	SIPE_DEBUG_INFO("media: sending %s (pt %d)", first->name, first->id);

	maybe_start_audio(s);
	return TRUE;
}

GList *sipe_backend_get_local_codecs(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
				     struct sipe_media_stream *stream)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	GList *list = NULL;

	if (s && s->remote_codecs) {
		/* answer / re-offer: what both sides support, in peer order */
		for (GList *l = s->remote_codecs; l; l = l->next)
			list = g_list_append(list, codec_copy(l->data));
		return list;
	}
	if (s && s->reliable)
		return g_list_append(NULL, sipe_backend_codec_new(127, "x-data", SIPE_MEDIA_APPLICATION, 90000, 0));
	if (s && s->type == SIPE_MEDIA_VIDEO) {
		struct sipe_backend_codec *v = sipe_backend_codec_new(122, "X-H264UC", SIPE_MEDIA_VIDEO, 90000, 0);
		sipe_backend_codec_add_optional_parameter(v, "packetization-mode", "1");
		if (s->media->share) {
			sipe_backend_codec_add_optional_parameter(v, "mst-mode", "NI-TC");
			list = g_list_append(list, v);
			return g_list_append(list, sipe_backend_codec_new(123, "x-ulpfecuc", SIPE_MEDIA_VIDEO, 90000, 0));
		}
		/* as Skype for Business offers it to the server of a conference */
		if (in_conference(s->media)) sipe_backend_codec_add_optional_parameter(v, "mst-mode", "NI-TC");
		return g_list_append(NULL, v);
	}
	list = g_list_append(list, sipe_backend_codec_new(9, "G722", SIPE_MEDIA_AUDIO, 8000, 1));
	list = g_list_append(list, sipe_backend_codec_new(0, "PCMU", SIPE_MEDIA_AUDIO, 8000, 1));
	list = g_list_append(list, sipe_backend_codec_new(8, "PCMA", SIPE_MEDIA_AUDIO, 8000, 1));
	return list;
}

/* ------------------------------------------------------------------ */
/* candidates                                                          */
/* ------------------------------------------------------------------ */

struct sipe_backend_candidate *sipe_backend_candidate_new(const gchar *foundation,
							  SipeComponentType component,
							  SipeCandidateType type,
							  SipeNetworkProtocol proto,
							  const gchar *ip, guint port,
							  const gchar *username,
							  const gchar *password)
{
	struct sipe_backend_candidate *c = g_new0(struct sipe_backend_candidate, 1);
	c->foundation = g_strdup(foundation);
	c->component = component;
	c->type = type;
	c->proto = proto;
	c->ip = g_strdup(ip);
	c->port = port;
	c->username = g_strdup(username);
	c->password = g_strdup(password);
	return c;
}

void sipe_backend_candidate_free(struct sipe_backend_candidate *c)
{
	if (!c) return;
	g_free(c->foundation);
	g_free(c->ip);
	g_free(c->base_ip);
	g_free(c->username);
	g_free(c->password);
	g_free(c);
}

gchar *sipe_backend_candidate_get_username(struct sipe_backend_candidate *c) { return g_strdup(c->username); }
gchar *sipe_backend_candidate_get_password(struct sipe_backend_candidate *c) { return g_strdup(c->password); }
gchar *sipe_backend_candidate_get_foundation(struct sipe_backend_candidate *c) { return g_strdup(c->foundation); }
gchar *sipe_backend_candidate_get_ip(struct sipe_backend_candidate *c) { return g_strdup(c->ip); }
guint sipe_backend_candidate_get_port(struct sipe_backend_candidate *c) { return c->port; }
gchar *sipe_backend_candidate_get_base_ip(struct sipe_backend_candidate *c) { return g_strdup(c->base_ip); }
guint sipe_backend_candidate_get_base_port(struct sipe_backend_candidate *c) { return c->base_port; }
guint32 sipe_backend_candidate_get_priority(struct sipe_backend_candidate *c) { return c->priority; }
void sipe_backend_candidate_set_priority(struct sipe_backend_candidate *c, guint32 p) { c->priority = p; }
SipeComponentType sipe_backend_candidate_get_component_type(struct sipe_backend_candidate *c) { return c->component; }
SipeCandidateType sipe_backend_candidate_get_type(struct sipe_backend_candidate *c) { return c->type; }
SipeNetworkProtocol sipe_backend_candidate_get_protocol(struct sipe_backend_candidate *c) { return c->proto; }

static SipeCandidateType type_from_nice(NiceCandidateType t)
{
	switch (t) {
	case NICE_CANDIDATE_TYPE_HOST:             return SIPE_CANDIDATE_TYPE_HOST;
	case NICE_CANDIDATE_TYPE_SERVER_REFLEXIVE: return SIPE_CANDIDATE_TYPE_SRFLX;
	case NICE_CANDIDATE_TYPE_PEER_REFLEXIVE:   return SIPE_CANDIDATE_TYPE_PRFLX;
	case NICE_CANDIDATE_TYPE_RELAYED:          return SIPE_CANDIDATE_TYPE_RELAY;
	}
	return SIPE_CANDIDATE_TYPE_ANY;
}

static NiceCandidateType type_to_nice(SipeCandidateType t)
{
	switch (t) {
	case SIPE_CANDIDATE_TYPE_SRFLX: return NICE_CANDIDATE_TYPE_SERVER_REFLEXIVE;
	case SIPE_CANDIDATE_TYPE_PRFLX: return NICE_CANDIDATE_TYPE_PEER_REFLEXIVE;
	case SIPE_CANDIDATE_TYPE_RELAY: return NICE_CANDIDATE_TYPE_RELAYED;
	default:                        return NICE_CANDIDATE_TYPE_HOST;
	}
}

static SipeNetworkProtocol proto_from_nice(NiceCandidateTransport t)
{
	switch (t) {
	case NICE_CANDIDATE_TRANSPORT_TCP_ACTIVE:  return SIPE_NETWORK_PROTOCOL_TCP_ACTIVE;
	case NICE_CANDIDATE_TRANSPORT_TCP_PASSIVE: return SIPE_NETWORK_PROTOCOL_TCP_PASSIVE;
	case NICE_CANDIDATE_TRANSPORT_TCP_SO:      return SIPE_NETWORK_PROTOCOL_TCP_SO;
	default:                                   return SIPE_NETWORK_PROTOCOL_UDP;
	}
}

static NiceCandidateTransport proto_to_nice(SipeNetworkProtocol p)
{
	switch (p) {
	case SIPE_NETWORK_PROTOCOL_TCP_ACTIVE:  return NICE_CANDIDATE_TRANSPORT_TCP_ACTIVE;
	case SIPE_NETWORK_PROTOCOL_TCP_PASSIVE: return NICE_CANDIDATE_TRANSPORT_TCP_PASSIVE;
	case SIPE_NETWORK_PROTOCOL_TCP_SO:      return NICE_CANDIDATE_TRANSPORT_TCP_SO;
	default:                                return NICE_CANDIDATE_TRANSPORT_UDP;
	}
}

/* Data streams have one component, but the SDP (and the core) want an RTCP
 * line for every candidate: mirror component 1 as component 2. */
static GList *mirror_rtcp(GList *list)
{
	GList *result = NULL;
	for (GList *l = list; l; l = l->next) {
		struct sipe_backend_candidate *c = l->data, *c2;
		result = g_list_append(result, c);
		if (c->component != SIPE_COMPONENT_RTP) continue;
		c2 = sipe_backend_candidate_new(c->foundation, SIPE_COMPONENT_RTCP, c->type, c->proto,
						c->ip, c->port, c->username, c->password);
		c2->base_ip = g_strdup(c->base_ip);
		c2->base_port = c->base_port;
		c2->priority = c->priority;
		result = g_list_append(result, c2);
	}
	g_list_free(list);
	return result;
}

static struct sipe_backend_candidate *cand_from_nice(const NiceCandidate *n,
						     const gchar *ufrag, const gchar *pwd)
{
	gchar ip[NICE_ADDRESS_STRING_LEN], base[NICE_ADDRESS_STRING_LEN];
	nice_address_to_string(&n->addr, ip);

	struct sipe_backend_candidate *c = sipe_backend_candidate_new(
		n->foundation, n->component_id, type_from_nice(n->type),
		proto_from_nice(n->transport), ip, nice_address_get_port(&n->addr),
		n->username ? n->username : ufrag, n->password ? n->password : pwd);
	if (nice_address_is_valid(&n->base_addr)) {   /* the other side's candidates have none */
		nice_address_to_string(&n->base_addr, base);
		c->base_ip = g_strdup(base);
		c->base_port = nice_address_get_port(&n->base_addr);
	}
	c->priority = n->priority;
	return c;
}

const gchar *sfb_core_public_ip(struct sipe_core_public *sipe_public);   /* vendor patch */

/* ICE-TCP (files, RDP) from behind NAT: libnice cannot allocate a TCP relay,
 * but the peer's Edge relay offers TCP-PASS candidates we can connect to
 * directly. The Edge only lets in addresses the peer gave permission to, and
 * the peer grants it for the addresses we announce — so announce our public
 * address (as the SIP server sees it) as a TCP-ACT server-reflexive candidate,
 * based on one of our TCP-PASS host sockets. */
static GList *add_public_tcp_active(struct sipe_backend_media_stream *s, GList *result,
				    const gchar *ufrag, const gchar *pwd)
{
	sfb_client *c = s->media ? s->media->client : NULL;
	const gchar *pub = c && c->public ? sfb_core_public_ip(c->public) : NULL;
	if (!pub) return result;
	struct sipe_backend_candidate *pass = NULL;
	for (GList *l = result; l; l = l->next) {
		struct sipe_backend_candidate *h = l->data;
		if (sipe_strequal(h->ip, pub)) return result;   /* not behind NAT, or libnice has it */
		if (!pass && h->type == SIPE_CANDIDATE_TYPE_HOST &&
		    h->proto == SIPE_NETWORK_PROTOCOL_TCP_PASSIVE && h->component == SIPE_COMPONENT_RTP)
			pass = h;
	}
	if (!pass) return result;
	struct sipe_backend_candidate *x = sipe_backend_candidate_new("9", SIPE_COMPONENT_RTP,
		SIPE_CANDIDATE_TYPE_SRFLX, SIPE_NETWORK_PROTOCOL_TCP_ACTIVE, pub, pass->port,
		ufrag, pwd);
	x->base_ip = g_strdup(pass->ip);
	x->base_port = pass->port;
	x->priority = 1684796927;   /* what Lync gives its TCP-ACT srflx */
	media_log("ICE-TCP: announcing %s (TCP-ACT srflx, base %s:%u) for the Edge permission",
		  pub, pass->ip, pass->port);
	return g_list_append(result, x);
}

GList *sipe_backend_get_local_candidates(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
					 struct sipe_media_stream *stream)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	gchar *ufrag = NULL, *pwd = NULL;
	GList *result = NULL;

	if (!s) return NULL;
	nice_agent_get_local_credentials(s->agent, s->sid, &ufrag, &pwd);

	for (guint comp = 1; comp <= s->n_comp; comp++) {
		GSList *list = nice_agent_get_local_candidates(s->agent, s->sid, comp);
		for (GSList *l = list; l; l = l->next) {
			NiceCandidate *n = l->data;
			if (nice_address_ip_version(&n->addr) != 4) continue;   /* IPv4 only */
			if ((n->transport != NICE_CANDIDATE_TRANSPORT_UDP) != s->reliable) continue;
			result = g_list_append(result, cand_from_nice(n, ufrag, pwd));
		}
		g_slist_free_full(list, (GDestroyNotify) nice_candidate_free);
	}
	if (s->reliable) result = add_public_tcp_active(s, result, ufrag, pwd);
	g_free(ufrag);
	g_free(pwd);
	return s->reliable ? mirror_rtcp(result) : result;
}

static GList *active_candidates(struct sipe_media_stream *stream, gboolean local)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	gchar *ufrag = NULL, *pwd = NULL;
	GList *result = NULL;

	if (!s) return NULL;
	if (local) nice_agent_get_local_credentials(s->agent, s->sid, &ufrag, &pwd);

	for (guint comp = 1; comp <= s->n_comp; comp++) {
		NiceCandidate *l = NULL, *r = NULL;
		if (nice_agent_get_selected_pair(s->agent, s->sid, comp, &l, &r))
			result = g_list_append(result, cand_from_nice(local ? l : r, ufrag, pwd));
	}
	g_free(ufrag);
	g_free(pwd);
	/* VbSS video with rtcp-mux: the peer never checks the RTCP component, so
	 * only RTP gets a pair. The core waits for two before the final re-INVITE
	 * (without it the peer's share window stays empty): RTCP rides on RTP. */
	gboolean mux_only_rtp = s->rtp && s->rtp->mux && s->n_comp == 2 &&
				g_list_length(result) == 1 && s->selected[SIPE_COMPONENT_RTP];
	return (s->reliable || mux_only_rtp) ? mirror_rtcp(result) : result;
}

GList *sipe_backend_media_stream_get_active_local_candidates(struct sipe_media_stream *stream)
{
	return active_candidates(stream, TRUE);
}

GList *sipe_backend_media_stream_get_active_remote_candidates(struct sipe_media_stream *stream)
{
	return active_candidates(stream, FALSE);
}

void sipe_backend_media_add_remote_candidates(SIPE_UNUSED_PARAMETER struct sipe_media_call *call,
					      struct sipe_media_stream *stream,
					      GList *candidates)
{
	struct sipe_backend_media_stream *s = stream->backend_private;
	GSList *per_comp[3] = { NULL, NULL, NULL };
	gboolean have_creds = FALSE;
	guint count = 0;

	if (!s) return;
	struct sipe_backend_media *bm = s->media;
	gboolean defer = s->reliable && bm && !bm->initiator && !bm->accepted;

	for (GList *l = candidates; l; l = l->next) {
		struct sipe_backend_candidate *c = l->data;
		if ((c->proto != SIPE_NETWORK_PROTOCOL_UDP) != s->reliable) continue;
		if (c->component < 1 || c->component > s->n_comp) continue;

		if (!have_creds && c->username && c->password) {
			if (defer) {
				g_free(s->deferred_user); s->deferred_user = g_strdup(c->username);
				g_free(s->deferred_pass); s->deferred_pass = g_strdup(c->password);
			} else {
				nice_agent_set_remote_credentials(s->agent, s->sid, c->username, c->password);
			}
			have_creds = TRUE;
		}

		NiceCandidate *n = nice_candidate_new(type_to_nice(c->type));
		n->stream_id = s->sid;
		n->component_id = c->component;
		n->transport = proto_to_nice(c->proto);
		n->priority = c->priority;
		g_strlcpy(n->foundation, c->foundation ? c->foundation : "1",
			  NICE_CANDIDATE_MAX_FOUNDATION);
		if (!c->ip || !nice_address_set_from_string(&n->addr, c->ip)) {
			nice_candidate_free(n);
			continue;
		}
		nice_address_set_port(&n->addr, c->port);
		if (c->base_ip && nice_address_set_from_string(&n->base_addr, c->base_ip))
			nice_address_set_port(&n->base_addr, c->base_port);
		n->username = g_strdup(c->username);
		n->password = g_strdup(c->password);
		per_comp[c->component] = g_slist_append(per_comp[c->component], n);
		count++;
	}

	if (defer) {
		for (guint comp = 1; comp <= 2; comp++)
			s->deferred[comp] = g_slist_concat(s->deferred[comp], per_comp[comp]);
		SIPE_DEBUG_INFO("media: %u remote TCP candidates for %s held until accepted",
				count, stream->id);
		return;
	}

	if (s->reliable) nice_verbose_until = g_get_monotonic_time() + 25 * G_USEC_PER_SEC;
	for (guint comp = 1; comp <= 2; comp++) {
		if (per_comp[comp] && comp <= s->n_comp)
			nice_agent_set_remote_candidates(s->agent, s->sid, comp, per_comp[comp]);
		g_slist_free_full(per_comp[comp], (GDestroyNotify) nice_candidate_free);
	}

	SIPE_DEBUG_INFO("media: %u remote %s candidates for %s", count,
			s->reliable ? "TCP" : "UDP", stream->id);
}

/* The user accepted the file: start the checks held back above. */
static void apply_deferred_candidates(struct sipe_backend_media_stream *s)
{
	if (!s->deferred[1] && !s->deferred[2]) return;
	if (s->deferred_user && s->deferred_pass)
		nice_agent_set_remote_credentials(s->agent, s->sid, s->deferred_user, s->deferred_pass);
	nice_verbose_until = g_get_monotonic_time() + 25 * G_USEC_PER_SEC;
	for (guint comp = 1; comp <= 2; comp++) {
		if (s->deferred[comp] && comp <= s->n_comp)
			nice_agent_set_remote_candidates(s->agent, s->sid, comp, s->deferred[comp]);
		g_slist_free_full(s->deferred[comp], (GDestroyNotify) nice_candidate_free);
		s->deferred[comp] = NULL;
	}
	SIPE_DEBUG_INFO("media: held remote TCP candidates for %s applied on accept", s->stream->id);
}

/* ------------------------------------------------------------------ */
/* public API (csipe.h)                                                */
/* ------------------------------------------------------------------ */

void sfb_call_start(sfb_client *c, const char *uri, bool video)
{
	if (!c || !uri) return;
	gchar *u = g_strdup(uri);
	dispatch_async(sfb_queue(), ^{
		if (c->valid && c->connected)
			sipe_core_media_initiate_call(c->public, u, video);
		g_free(u);
	});
}

void sfb_call_accept(sfb_client *c, void *call)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!c->valid || !media_alive(c, mc) || mc->backend_private->accepted) return;
#ifdef SFB_RDP
		if (mc->backend_private->meeting) {
			if (mc->backend_private->streams) return;   /* on its way */
			call_event(mc->backend_private, SFB_CALL_CONNECTING, NULL);
			sfb_appshare_meeting_join(mc);
			return;
		}
#endif
		sipe_backend_media_accept(mc->backend_private, TRUE);
	});
}

void sfb_call_add_video(sfb_client *c, void *call)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!c->valid || !c->connected || !media_alive(c, mc)) return;
		struct sipe_backend_media *m = mc->backend_private;
		if (m->share || m->ending || !m->accepted ||
		    sipe_core_media_get_stream_by_id(mc, "video")) return;
		/* We make this offer, also on a call the other side started: from
		 * here on the re-INVITEs that settle the streams are ours. */
		m->initiator = TRUE;
		SIPE_DEBUG_INFO("media: adding video to the call with %s", m->with ? m->with : "?");
		if (!sipe_media_stream_add(mc, "video", SIPE_MEDIA_VIDEO, SIPE_ICE_RFC_5245, TRUE, 100))
			sipe_backend_notify_error(c->public, "Video", "Could not turn on video in the call");
		/* the re-INVITE goes out once the new stream has gathered candidates */
	});
}

/* sfb_queue: until the server knows whether we have a camera */
static void video_direction(sfb_client *c, struct sipe_media_call *mc, guint tries)
{
	if (!c->valid || !c->connected || !media_alive(c, mc) || !mc->backend_private) return;
	struct sipe_backend_media *m = mc->backend_private;
	if (m->ending) return;
	if (sfb_core_media_video_direction(mc, m->camera) || !tries) { m->directing = FALSE; return; }
	m->directing = TRUE;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC), sfb_queue(), ^{
		video_direction(c, mc, tries - 1);
	});
}

void sfb_call_conference_video(sfb_client *c, void *call, bool camera)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!c->valid || !c->connected || !media_alive(c, mc)) return;
		struct sipe_backend_media *m = mc->backend_private;
		if (m->share || m->ending || !m->accepted) return;
		m->camera = camera;
		if (!sipe_core_media_get_stream_by_id(mc, "video")) {
			m->initiator = TRUE;   /* see sfb_call_add_video() */
			SIPE_DEBUG_INFO("media: asking the conference for video, our camera is %s", camera ? "on" : "off");
			if (!sipe_media_stream_add(mc, "video", SIPE_MEDIA_VIDEO, SIPE_ICE_RFC_5245, TRUE, 100)) {
				if (camera) sipe_backend_notify_error(c->public, "Video", "Could not turn on video in the call");
				return;
			}
		}
		if (!m->directing) video_direction(c, mc, 60);
	});
}

void sfb_media_add_person(struct sipe_core_public *sipe_public,
			  struct sipe_media_call *call, const gchar *who);   /* vendor patch */

void sfb_call_add_person(sfb_client *c, void *call, const char *uri)
{
	if (!c || !uri || !*uri) return;
	gchar *who = g_str_has_prefix(uri, "sip:") ? g_strdup(uri) : g_strconcat("sip:", uri, NULL);
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (c->valid && c->connected && media_alive(c, mc) &&
		    !mc->backend_private->share && !mc->backend_private->ending &&
		    mc->backend_private->accepted)
			sfb_media_add_person(c->public, mc, who);
		g_free(who);
	});
}

/* people are being added to this direct call (or that has failed) */
void sfb_backend_media_adding(struct sipe_media_call *call, gboolean adding)
{
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	struct sipe_backend_media *m = call->backend_private;
	sfb_emit(m->client, SFB_EV_CALL_ADDING, m->with, NULL, NULL, NULL, adding, 0, call);
#else
	(void) call; (void) adding;
#endif
}

static void set_muted(struct sipe_backend_media *m, gboolean muted)
{
	m->muted = muted;
	for (GList *l = m->streams; l; l = l->next) {
		struct sipe_backend_media_stream *s = l->data;
		if (s->rtp) {
			g_mutex_lock(&s->rtp->lock);
			sfb_audio_set_muted(s->rtp->audio, muted);
			g_mutex_unlock(&s->rtp->lock);
		}
	}
}

gboolean sfb_backend_media_muted(struct sipe_media_call *call)
{
	return call->backend_private && call->backend_private->muted;
}

void sfb_backend_media_mute(struct sipe_media_call *call, gboolean refused)
{
	struct sipe_backend_media *m = call->backend_private;
	if (!m || m->ending) return;
	set_muted(m, TRUE);
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	sfb_emit(m->client, SFB_EV_CALL_MUTED, m->with, NULL, NULL, NULL, refused, 0, call);
#else
	(void) refused;
#endif
}

/* the conference takes the direct call over: a microphone muted in either stays muted */
void sfb_backend_media_take_over(struct sipe_media_call *conference, struct sipe_media_call *direct)
{
	if (direct->backend_private->muted) set_muted(conference->backend_private, TRUE);
}

void sfb_backend_media_wait(struct sipe_media_call *call, gboolean waits)
{
	struct sipe_backend_media *m = call->backend_private;
	if (!m) return;
	m->waits = waits;
	if (waits || m->ending) return;
	for (GList *l = m->streams; l; l = l->next) maybe_start_audio(l->data);
}

void sfb_call_hangup(sfb_client *c, void *call)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!c->valid || !media_alive(c, mc)) return;
		struct sipe_backend_media *m = mc->backend_private;
		SIPE_DEBUG_INFO("media: hangup requested by the UI (%s)", m->with ? m->with : "?");
#ifdef SFB_RDP
		if (m->meeting) {
			sfb_appshare_meeting_ended(c, mc, TRUE);
			sfb_media_meeting_drop(mc);
			return;
		}
#endif
		if (!m->initiator && !m->accepted)
			sipe_backend_media_reject(m, TRUE);
		else
			sipe_backend_media_hangup(m, TRUE);
	});
}

void sfb_screen_control(sfb_client *c, void *call, bool want)
{
#ifdef SFB_RDP
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		if (c->valid && media_alive(c, call)) sfb_appshare_control(call, want);
	});
#else
	(void) c; (void) call; (void) want;
#endif
}

void sfb_screen_input(sfb_client *c, void *call, sfb_input kind, int x, int y, int value)
{
#ifdef SFB_RDP
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		if (c->valid && media_alive(c, call)) sfb_appshare_input(call, kind, x, y, value);
	});
#else
	(void) c; (void) call; (void) kind; (void) x; (void) y; (void) value;
#endif
}

void sfb_screen_set_input(sfb_client *c, sfb_input_cb cb, void *ctx)
{
	if (!c) return;
	c->input_cb = cb;
	c->input_ctx = ctx;
}

bool sfb_screen_over_rdp(void *call)
{
#ifdef SFB_RDP
	return call && sfb_appshare_wants_picture(call);
#else
	(void) call;
	return false;
#endif
}

void sfb_screen_frame(sfb_client *c, void *call, const uint8_t *bgrx, size_t stride, unsigned w, unsigned h)
{
#ifdef SFB_RDP
	if (!c || !call || !bgrx || !sfb_appshare_picture(call, bgrx, stride, w, h)) return;
	dispatch_async(sfb_queue(), ^{
		if (c->valid && media_alive(c, call)) sfb_appshare_picture_came(call);
	});
#else
	(void) c; (void) call; (void) bgrx; (void) stride; (void) w; (void) h;
#endif
}

void sfb_call_mute(sfb_client *c, void *call, bool muted)
{
	if (!c) return;
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		if (!c->valid || !media_alive(c, mc)) return;
		set_muted(mc->backend_private, muted);
		/* the others in a conference see it */
		struct sipe_media_stream *stream = sipe_core_media_get_stream_by_id(mc, "audio");
		if (stream && stream->mute_cb) stream->mute_cb(stream, muted);
	});
}

/* the thread of the recording: the disk is full, for example */
static void record_failed(void *ctx)
{
	struct record_watch *w = ctx;
	dispatch_async(sfb_queue(), ^{
		if (media_alive(w->client, w->call) && w->call->backend_private &&
		    sipe_strequal(w->call->backend_private->record_path, w->path))
			record_end(w->call->backend_private, "The recording could not be written to the disk");
	});
}

void sfb_call_record(sfb_client *c, void *call, const char *path)
{
	if (!c) return;
	gchar *file = g_strdup(path);
	dispatch_async(sfb_queue(), ^{
		struct sipe_media_call *mc = call;
		struct sipe_backend_media *m = c->valid && media_alive(c, mc) ? mc->backend_private : NULL;
		if (!m || m->ending || m->ended_emitted) { g_free(file); return; }
		if (!file) { record_end(m, NULL); return; }
		if (m->record) { g_free(file); return; }
		gchar *err = NULL;
		struct record_watch *w = g_new0(struct record_watch, 1);
		w->client = c; w->call = mc; w->path = g_strdup(file);
		m->record = sfb_record_open(file, NULL, record_failed, w, &err);
		if (!m->record) {
			SIPE_LOG_WARNING("media: no recording: %s", err);
			sfb_emit(c, SFB_EV_CALL_RECORDING, file, err, NULL, NULL, 0, 0, mc);
			record_watch_free(w);
			g_free(err);
			g_free(file);
			return;
		}
		m->record_path = file;
		m->record_watch = w;
		for (GList *l = m->streams; l; l = l->next) {
			struct sipe_backend_media_stream *s = l->data;
			if (s->type != SIPE_MEDIA_AUDIO || !s->rtp) continue;
			g_mutex_lock(&s->rtp->lock);
			s->rtp->record = m->record;
			g_mutex_unlock(&s->rtp->lock);
		}
		SIPE_LOG_INFO_NOFORMAT("media: recording started");
		sfb_emit(c, SFB_EV_CALL_RECORDING, file, NULL, NULL, NULL, 1, 0, mc);
	});
}
