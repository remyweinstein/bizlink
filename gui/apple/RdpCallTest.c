/* A window shared over RDP in a real call: two clients of the application in one
 * process, scripts/test_rdp_call.py carries SIP between them, the media goes over
 * ICE-TCP. Anna shares with RDP only, as Skype for Business does with a window;
 * Boris is BizLink as it is. GPLv2+.
 *
 * RdpCallTest port window   the RDP line alone, from the start; Boris asks for control and gets it
 * RdpCallTest port switch   the picture starts as video, goes over to RDP and back, twice:
 *                           first the video line is closed, then only paused
 * RdpCallTest port pause    the video is paused and nobody answers over RDP: the call goes on
 * RdpCallTest port silent   the video never comes, the RDP line takes over; what the viewer said
 *                           before that is lost. The next screen of the same person is offered
 *                           both ways and taken over RDP alone
 * RdpCallTest port late     the same, but what the viewer said has waited for the sharer
 * RdpCallTest port meeting  Boris joins a meeting; the script is its server, Anna its application
 *                           sharing server. She has only the sign of a pause at first, he calls
 *                           again. He looks at the first screen and declines the second
 * RdpCallTest port share    the other way round: Anna is BizLink as it is and shows her screen,
 *                           the script declines the video line for Boris. He asks for control,
 *                           she refuses, lets him, and takes it back
 * RdpCallTest port rdp      the same, with the screen offered over RDP alone
 * RdpCallTest port present  the same in a meeting: Boris is its server for screens
 * RdpCallTest port early    RDP answers at once, the video comes later and is shown instead */
#include "../../vendor/sipe/src/core/sipe-media.c"   /* to send what SfB sends */
#include "csipe.h"
#include "sfb-pipe.h"

/* sfb-private.h cannot be included next to the core's headers */
#ifdef SFB_PORTABLE
#define sfb_queue() ((dispatch_queue_t) NULL)
#define DISPATCH_TIME_NOW 0
#define dispatch_main() g_main_loop_run(g_main_loop_new(NULL, FALSE))
#else
dispatch_queue_t sfb_queue(void);
#endif
struct sfb_client { struct sipe_core_public *public; /* and more */ };

#include "RdpTestServer.h"

static sfb_client *anna, *boris;
static struct sipe_media_call *sharing;
static struct sipe_media_stream *line;
static struct sfb_pipe *server;
static int connected;
static gboolean switching, pausing, silent, late, early, meeting, controlling, showing, rdp_alone, presenting;
static int offered;
static volatile gint video_seen, picture_seen;
static int step;

static void say(const char *text) { printf("%s\n", text); fflush(stdout); }

static void later(int ms, void (^block)(void))
{
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * (int64_t) NSEC_PER_MSEC), sfb_queue(), block);
}

/* ---- Anna: what Skype for Business does ---- */

static void to_server(struct sipe_media_stream *stream)
{
	guint8 buf[2048];
	gssize n;
	while ((n = sipe_backend_media_stream_read(stream, buf, sizeof buf)) > 0)
		if (server) sfb_pipe_write(server, buf, (gsize) n);
}

static gboolean from_server(void *ctx, const guint8 *data, gsize len)
{
	(void) ctx;
	if (line) sipe_media_stream_write(line, (gpointer) data, len);
	return TRUE;
}

static void leave_server(void)
{
	if (server) sfb_pipe_close(server);
	server = NULL;
}

/* the RDP side of the sharer: a new connection each time */
static void serve(void)
{
	int peer;
	leave_server();
	server = sfb_pipe_open(sfb_queue(), 256 * 1024, from_server, NULL, &peer);
	CHECK(server);
	g_atomic_int_set(&close_server, 0);
	g_thread_new("server", server_main, GINT_TO_POINTER(peer));
	line->read_cb = to_server;
}

static void throw_away(struct sipe_media_stream *stream)
{
	guint8 buf[2048];
	while (sipe_backend_media_stream_read(stream, buf, sizeof buf) > 0) ;
}

static void share_window(void)
{
	sharing = sipe_media_call_new((struct sipe_core_private *) anna->public, "sip:boris@example.org", NULL,
				      SIPE_ICE_RFC_5245, SIPE_MEDIA_CALL_INITIATOR | SIPE_MEDIA_CALL_NO_UI);
	CHECK(sharing);
	line = sipe_media_stream_add(sharing, "applicationsharing", SIPE_MEDIA_APPLICATION, SIPE_ICE_RFC_5245, TRUE, 0);
	CHECK(line);
	sipe_media_stream_add_extra_attribute(line, "mid", "1");
	sipe_media_stream_add_extra_attribute(line, "x-applicationsharing-session-id", "1");
	sipe_media_stream_add_extra_attribute(line, "x-applicationsharing-role", "sharer");
	sipe_media_stream_add_extra_attribute(line, "x-applicationsharing-media-type", "rdp");
	sipe_media_stream_add_extra_attribute(line, "x-applicationsharing-contentflow", "sendonly");
	serve();
}

/* ---- Anna goes from one line to the other ---- */

static void invite(void)
{
	sipe_invite_call((struct sipe_media_call_private *) sharing, sipe_media_send_final_ack);
}

static void to_rdp(gboolean pause)
{
	struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(sharing, "video");
	CHECK(video);
	line = sipe_core_media_get_stream_by_id(sharing, "applicationsharing");
	CHECK(line);
	serve();
	if (pause) {
		sipe_backend_stream_hold(sharing, video, TRUE);
	} else {
		struct sdpmedia *closed = g_new0(struct sdpmedia, 1);
		closed->name = g_strdup("video");
		sipe_core_media_stream_end(video);
		struct sipe_media_call_private *call_private = (struct sipe_media_call_private *) sharing;
		call_private->failed_media = g_slist_append(call_private->failed_media, closed);
	}
	invite();
}

static void to_video(void)
{
	struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(sharing, "video");
	leave_server();
	g_atomic_int_set(&close_server, 1);
	line->read_cb = throw_away;
	g_atomic_int_set(&video_seen, 0);
	if (video) {
		sipe_backend_stream_unhold(sharing, video, TRUE);
		invite();
	} else {
		video = sipe_media_stream_add(sharing, "video", SIPE_MEDIA_VIDEO, SIPE_ICE_RFC_5245, TRUE, VIDEO_SSRC_COUNT);
		CHECK(video);   /* the INVITE goes once it has its candidates */
		sipe_media_stream_add_extra_attribute(video, "sendonly", NULL);
	}
}

static void leave_unread(struct sipe_media_stream *stream) { (void) stream; }

/* a key frame, all the time: only its way matters */
static void send_video(void)
{
	static const guint8 frame[] = { 0,0,0,8, 0x67,0x42,0xe0,0x1f,0x8c,0x8d,0x40,0x50, 0,0,0,4, 0x68,0xce,0x3c,0x80,
					0,0,0,6, 0x65,0x88,0x84,0x00,0x10,0xff };
	static uint32_t at;
	if (sharing) sfb_video_send(anna, sharing, frame, sizeof frame, at += 9000);
	later(100, ^{ send_video(); });
}

static void next(const char *what)
{
	say(what);
	if (silent || late) step = 4;
	if (early) {
		step = 4;
		if (g_str_equal(what, "PICTURE")) { later(300, ^{ send_video(); }); return; }
	}
	if (pausing && step == 0) {
		step = 4;
		later(300, ^{
			struct sipe_media_stream *video = sipe_core_media_get_stream_by_id(sharing, "video");
			sipe_backend_stream_hold(sharing, video, TRUE);
			invite();
			later(1500, ^{
				g_atomic_int_set(&video_seen, 0);
				sipe_backend_stream_unhold(sharing, video, TRUE);
				invite();
			});
		});
		return;
	}
	if (meeting) return;   /* the script goes on */
	if (controlling) return;   /* event() goes on */
	if (!switching) step = 4;
	switch (step++) {
	case 0: later(300, ^{ g_atomic_int_set(&picture_seen, 0); to_rdp(FALSE); }); break;
	case 1: later(300, ^{ to_video(); }); break;
	case 2: later(300, ^{ g_atomic_int_set(&picture_seen, 0); to_rdp(TRUE); }); break;
	case 3: later(300, ^{ to_video(); }); break;
	default: later(300, ^{ line = NULL; sfb_call_hangup(anna, sharing); sharing = NULL; }); break;
	}
}

/* ---- Anna: the application, with a screen to show ---- */

static int asked;

static void show_screen(void)
{
	/* as the capture does: from a thread of its own, once the call goes on */
	static guint8 *pixels;
	if (!pixels) {
		pixels = g_malloc(1000 * 600 * 4);
		for (guint i = 0; i < 1000 * 600; i++) {
			guint8 *p = pixels + i * 4;
			p[0] = i % 1000 < 500 ? 200 : 10; p[1] = 50; p[2] = i % 1000 < 500 ? 10 : 200; p[3] = 0;
		}
	}
	if (sfb_screen_over_rdp(sharing)) sfb_screen_frame(anna, sharing, pixels, 4000, 1000, 600);
	else say("ERROR not over RDP");
}

static void done_to_screen(void *ctx, void *call, int kind, int x, int y, int value)
{
	CHECK(call == sharing);
	(void) ctx;
	printf("INPUT %d %d,%d %d\n", kind, x, y, value);
	fflush(stdout);
}

static void anna_control(int state)
{
	printf("ANNA CONTROL %d\n", state);
	if (state == SFB_CONTROL_REQUESTED) later(50, ^{ sfb_screen_control(anna, sharing, ++asked > 1); });
	if (state == SFB_CONTROL_GRANTED) later(700, ^{ sfb_screen_control(anna, sharing, false); });
}

static void boris_control(void *call, int state)
{
	static gboolean had;
	printf("BORIS CONTROL %d\n", state);
	if (state == SFB_CONTROL_AVAILABLE && !had) later(300, ^{ sfb_screen_control(boris, call, true); });
	if (state == SFB_CONTROL_REFUSED) later(50, ^{ sfb_screen_control(boris, call, true); });
	if (state == SFB_CONTROL_GRANTED) {
		had = TRUE;
		sfb_screen_input(boris, call, SFB_INPUT_LEFT, 30, 40, 1);
	}
	if (state == SFB_CONTROL_AVAILABLE && had) later(300, ^{ sfb_call_hangup(anna, sharing); });
}

/* ---- Boris: the application ---- */

static void video(void *ctx, void *call, sfb_video_kind kind, const uint8_t *data, size_t len, unsigned w, unsigned h)
{
	/* neither the empty picture nor the sign of a pause is shown */
	if (kind == SFB_VIDEO_PIXELS && (w <= 64 || !memcmp(data, data + 4, len - 4))) say("ERROR empty picture");
	(void) ctx; (void) call;
	if (showing) {
		const guint8 *l = data + (300 * w + 100) * 4, *r = data + (300 * w + 900) * 4;
		if (kind == SFB_VIDEO_PIXELS && w == 1000 && h == 600 && abs(l[0] - 200) < 9 && abs(r[2] - 200) < 9 &&
		    g_atomic_int_compare_and_exchange(&picture_seen, 0, 1)) say("PICTURE");
		return;
	}
	if (kind == SFB_VIDEO_FRAME && g_atomic_int_compare_and_exchange(&video_seen, 0, 1))
		dispatch_async(sfb_queue(), ^{ next("VIDEO"); });
	if (kind == SFB_VIDEO_PIXELS && picture_right(data, len, w, h) &&
	    g_atomic_int_compare_and_exchange(&picture_seen, 0, 1))
		dispatch_async(sfb_queue(), ^{ next("PICTURE"); });
}

static void event(void *ctx, const sfb_event *ev)
{
	gboolean viewer = ctx != NULL;
	void *call = ev->ptr;
	switch (ev->kind) {
	case SFB_EV_CONNECTED:
		if (++connected == 2) later(200, ^{
			if (meeting) {
				sfb_conf_join(boris, "conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:M1", false);
				return;
			}
			if (!switching && !showing) { share_window(); return; }
			sfb_share_start(anna, presenting ? "sip:owner@example.org;gruu;opaque=app:conf:audio-video:id:m1"
							 : "sip:boris@example.org", rdp_alone);
			if (silent) later(14500, ^{ to_rdp(FALSE); });
			else if (late) later(14500, ^{ to_rdp(FALSE); to_server(line); });
			else if (early || showing) ;
			else send_video();
		});
		break;
	case SFB_EV_CALL:
		printf("%s %d%s\n", viewer ? "BORIS" : "ANNA", (int) ev->n1, ev->n2 ? " screen" : "");
		if (!viewer && ev->n1 == SFB_CALL_OUTGOING) sharing = call;
		if (!viewer && showing && ev->n1 == SFB_CALL_ACTIVE) later(300, ^{ show_screen(); });
		if (!viewer && ev->n1 == SFB_CALL_OUTGOING && (late || early)) later(20, ^{
			line = sipe_core_media_get_stream_by_id(sharing, "applicationsharing");
			CHECK(line);
			if (early) serve();
			else line->read_cb = leave_unread;
		});
		if (meeting && !viewer && ev->n1 == SFB_CALL_INCOMING) later(50, ^{
			/* called as the server that has the screen */
			sharing = call;
			line = sipe_core_media_get_stream_by_id(sharing, "applicationsharing");
			CHECK(line);
			line->writable_cb = NULL;
			sipe_media_stream_set_data(line, NULL, NULL);
			static int calls;
			draw_small = calls++ == 0;
			W = draw_small ? 32 : 1000;
			H = draw_small ? 32 : 600;
			serve();
			sfb_call_accept(anna, call);
		});
		if (meeting && !viewer && ev->n1 == SFB_CALL_ENDED) {
			line = NULL;
			leave_server();
		}
		if (ev->b && g_str_equal(ev->b, "again")) break;   /* nobody is asked */
		if (meeting && viewer && ev->n1 == SFB_CALL_INCOMING && ++offered > 1)
			later(50, ^{ sfb_call_hangup(boris, call); });
		else if (viewer && ev->n1 == SFB_CALL_INCOMING) later(50, ^{ sfb_call_accept(boris, call); });
		if (meeting && viewer && ev->n1 == SFB_CALL_ENDED) {
			if (offered == 2) later(1000, ^{ say("DONE"); exit(0); });
		} else if (viewer && ev->n1 == SFB_CALL_ENDED && silent) {
			silent = switching = FALSE;
			later(500, ^{ g_atomic_int_set(&picture_seen, 0); share_window(); });
		} else if (viewer && ev->n1 == SFB_CALL_ENDED) later(300, ^{ say("DONE"); exit(0); });
		break;
	case SFB_EV_CHAT_ATTENDEE:
		if (ev->a) printf("WHO %s %s %d %d %d\n", ev->a, ev->b ? ev->b : "-", (int) ev->n1,
				  (int) (ev->n2 >> 32), (int) (guint32) ev->n2);
		else printf("WHO begins\n");
		break;
	case SFB_EV_CALL_CONTROL:
		if (showing) {
			if (viewer) boris_control(call, (int) ev->n1);
			else anna_control((int) ev->n1);
			break;
		}
		if (!viewer || !controlling) break;
		printf("CONTROL %d %dx%d\n", (int) ev->n1, (int) (ev->n2 >> 16), (int) (ev->n2 & 0xffff));
		/* once the whole picture has been seen: their pointer goes when ours comes */
		if (ev->n1 == SFB_CONTROL_AVAILABLE) later(1000, ^{ sfb_screen_control(boris, call, true); });
		if (ev->n1 == SFB_CONTROL_GRANTED) {
			sfb_screen_input(boris, call, SFB_INPUT_LEFT, 30, 40, 1);
			sfb_screen_input(boris, call, SFB_INPUT_LEFT, 30, 40, 0);
			later(500, ^{
				g_mutex_lock(&heard_lock);
				printf("HEARD %s\n", heard ? heard->str : "");
				g_mutex_unlock(&heard_lock);
				controlling = FALSE;
				next("CONTROLLED");
			});
		}
		break;
	case SFB_EV_NOTIFY_ERROR: printf("ERROR %s: %s\n", ev->a, ev->b); break;
	case SFB_EV_LOG: fprintf(stderr, "%s\n", ev->a); break;
	default: break;
	}
	fflush(stdout);
}

static sfb_client *sign_in(const char *who, const char *port, void *ctx)
{
	const sfb_config config = {
		.signin = who, .server = "127.0.0.1", .port = port, .password = "smoke",
		.transport = SFB_TRANSPORT_TCP, .auth = SFB_AUTH_NTLM, .debug = g_getenv("RDP_CALL_DEBUG") != NULL
	};
	const char *error = NULL;
	sfb_client *c = sfb_client_new(&config, event, ctx, &error);
	CHECK(c);
	return c;
}

int main(int argc, char **argv)
{
	CHECK(argc == 3);
	pausing = g_str_equal(argv[2], "pause");
	silent = g_str_equal(argv[2], "silent");
	late = g_str_equal(argv[2], "late");
	early = g_str_equal(argv[2], "early");
	meeting = g_str_equal(argv[2], "meeting");
	rdp_alone = g_str_equal(argv[2], "rdp");
	presenting = g_str_equal(argv[2], "present");
	showing = rdp_alone || presenting || g_str_equal(argv[2], "share");
	encrypted = g_str_equal(argv[2], "window");   /* RC4, as SfB does: OpenSSL may not have it */
	switching = pausing || silent || late || early || g_str_equal(argv[2], "switch");
	controlling = grant_at_once = g_str_equal(argv[2], "window");
#ifndef SFB_PORTABLE
	signal(SIGPIPE, SIG_IGN);
#endif
	anna = sign_in("anna@example.org", argv[1], NULL);
	boris = sign_in("boris@example.org", argv[1], &boris);
	sfb_video_set_sink(boris, video, NULL);
	if (showing) sfb_screen_set_input(anna, done_to_screen, NULL);
	sfb_client_connect(anna);
	sfb_client_connect(boris);
	dispatch_main();
}
