/* Adding a person to a direct call, against scripts/test_add_person.py.
 * The media core is compiled in here, so that the moment the conference audio
 * connects can be simulated without ICE and without an audio device. GPLv2+. */
#include "../../vendor/sipe/src/core/sipe-media.c"
#include "csipe.h"
#include <dispatch/dispatch.h>
#include <stdio.h>

/* sfb-private.h cannot be included next to the core's headers */
dispatch_queue_t sfb_queue(void);
struct sfb_client { struct sipe_core_public *public; /* and more */ };

static sfb_client *client;
static gboolean refuse, leave, camera, follow, cross, theirs, microphone, meet, linked, heard, manage, plan, file;
static gchar *recording;
static const char *sent;
static struct sipe_media_call *meeting;
static void *direct;

static void later(int ms, void (^block)(void))
{
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * (int64_t)NSEC_PER_MSEC), sfb_queue(), block);
}

static gboolean is_call(G_GNUC_UNUSED gpointer key, gpointer value, gpointer call)
{
	return value == call;
}

static void finish(void)
{
	later(500, ^{ printf("DONE\n"); fflush(stdout); exit(0); });
}

/* The new meeting is there, with its audio if it was asked for. */
static void met(void)
{
	if (meet && !manage && linked && heard) finish();
}

/* We are in the conference they made: the direct call goes on until it is ended. */
static void followed(void)
{
	struct sipe_core_private *sipe_private = (struct sipe_core_private *) client->public;
	GSList *entry;

	if (g_hash_table_size(sipe_private->media_calls) > 1) {
		later(50, ^{ followed(); });
		return;
	}
	g_assert_cmpuint(g_hash_table_size(sipe_private->media_calls), ==, 1);
	g_assert_null(g_hash_table_find(sipe_private->media_calls, (GHRFunc) is_call, direct));
	for (entry = sipe_private->sessions; entry; entry = entry->next)
		g_assert_null(((struct sip_session *) entry->data)->sfb_follows);
	printf("REPLACED\n");
	finish();
}

/* Waits for the answer to our INVITE, then goes on as if ICE had connected. */
static void answered(struct sipe_media_call *call, gboolean conference)
{
	struct sipe_core_private *sipe_private = (struct sipe_core_private *) client->public;
	struct sip_dialog *dialog;

	if (!g_hash_table_find(sipe_private->media_calls, (GHRFunc) is_call, call)) return; /* refused or ended */
	dialog = sipe_media_get_sip_dialog(call);
	if (!dialog || !dialog->theirtag) {
		later(50, ^{ answered(call, conference); });
		return;
	}
	if (conference) {
		struct sipe_media_call_private *call_private = SIPE_MEDIA_CALL_PRIVATE;
		g_assert_true(sfb_media_take_over(call_private));
		if (follow) {
			g_assert_nonnull(call_private->conference_session->sfb_follows);
			g_assert_cmpuint(g_hash_table_size(sipe_private->media_calls), ==, 2);
			followed();
			return;
		}
		g_assert_null(call_private->conference_session->sfb_replaces);
		g_assert_null(call_private->conference_session->sfb_follows);
		g_assert_cmpuint(g_hash_table_size(sipe_private->media_calls), ==, 1);
		printf("REPLACED\n");
		if (microphone) {   /* muted in the direct call, and so it stays */
			sipe_backend_media_accept(call->backend_private, FALSE);
			g_assert_true(sfb_backend_media_muted(call));
			later(700, ^{
				/* faster than the server: only what is left in the end counts */
				sfb_call_mute(client, call, false);
				sfb_call_mute(client, call, true);
				sfb_call_mute(client, call, false);
			});
			return;
		}
		if (camera) {   /* somebody there has a camera: we only look */
			meeting = call;
			sipe_private->server_av_encryption_policy = SIPE_ENCRYPTION_POLICY_REQUIRED;
			sipe_backend_media_accept(call->backend_private, FALSE);
			sfb_call_conference_video(client, call, false);
			return;
		}
		finish();
		return;
	}
	sipe_backend_media_accept(call->backend_private, FALSE);
	if (follow) return;   /* the other side adds */
	if (recording) {
		sfb_call_record(client, call, "/nonexistent/call.wav");
		sfb_call_record(client, call, recording);
		sfb_call_record(client, call, recording);   /* it is on already */
		later(600, ^{ sfb_call_hangup(client, call); });
		return;
	}
	if (cross || theirs) {
		struct sipe_media_stream *stream = sipe_core_media_get_stream_by_id(call, "audio");
		SIPE_MEDIA_STREAM_PRIVATE->established = TRUE;   /* as if ICE had connected */
		sipe_private->server_av_encryption_policy = SIPE_ENCRYPTION_POLICY_REQUIRED;
		/* the camera of either side, or of both at the same time */
		if (cross) sfb_call_add_video(client, call);
		else sip_transport_info(sipe_private, "", "", dialog, NULL);   /* now it is their turn */
		later(6000, ^{
			struct sipe_media_stream *stream = sipe_core_media_get_stream_by_id(call, "video");
			g_assert_true(g_hash_table_find(sipe_private->media_calls, (GHRFunc) is_call, call) != NULL);
			g_assert_nonnull(stream);
			g_assert_true(SIPE_MEDIA_STREAM_PRIVATE->remote_candidates_and_codecs_set);
			printf("KEPT\n");
			finish();
		});
		return;
	}
	if (microphone) sfb_call_mute(client, call, true);
	sfb_call_add_person(client, call, "sip:boris@example.org");
	sfb_call_add_person(client, call, "sip:boris@example.org"); /* twice is once */
	sfb_call_add_person(client, call, "sip:anna@example.org");  /* already here */
	if (leave) {
		sfb_call_hangup(client, call);
		later(700, ^{ finish(); });
	}
}

static void event(G_GNUC_UNUSED void *ctx, const sfb_event *ev)
{
	void *call = ev->ptr;
	switch (ev->kind) {
	case SFB_EV_CONNECTED:
		later(100, ^{
			struct sipe_core_private *sipe_private = (struct sipe_core_private *) client->public;
			SIPE_CORE_PRIVATE_FLAG_SET(OCS2007);
			SIPE_CORE_PRIVATE_FLAG_SET(LYNC2013);
			SIPE_CORE_PRIVATE_FLAG_SET(SFB);
			if (microphone) {   /* the user is in the meeting with another device too */
				g_free(sipe_private->contact);
				sipe_private->contact = g_strdup("<sip:test@example.org;opaque=user:epid:OursAA;gruu>");
			}
			g_free(sipe_private->focus_factory_uri);
			sipe_private->focus_factory_uri = g_strdup("sip:test@example.org;gruu;opaque=app:conf:focusfactory");
			sipe_private->conf_mcu_types = g_slist_append(sipe_private->conf_mcu_types, g_strdup("audio-video"));
			if (file) {   /* "file-late": they send one to us */
				if (sent) sfb_ft_send(client, "sip:anna@example.org", sent);
			} else if (plan) sfb_conf_plan(client, "A&B <100%s>", 1767225600, 7);
			else if (meet) sfb_conf_new(client, !heard);
			else sfb_call_start(client, "sip:anna@example.org", false);
		});
		break;
	case SFB_EV_CALL: {
		gboolean conference = strstr(ev->a, "app:conf:audio-video") != NULL;
		printf("CALL %s %d\n", conference ? "conference" : ev->a, (int) ev->n1);
		if (recording && ev->n1 == SFB_CALL_ENDED) finish();
		if (meet && !heard) { heard = TRUE; met(); }
		if (ev->n1 == SFB_CALL_OUTGOING && !meet) {
			if (!conference) direct = call;
			later(50, ^{ answered(call, conference); });
		}
		break;
	}
	case SFB_EV_FT:
		printf("FILE %d %s\n", (int) ev->n1, ev->d ? ev->d : "-");
		if (ev->n1 == SFB_FT_GONE) finish();
		if (ev->n1 == SFB_FT_OFFER) later(300, ^{   /* the minute is over */
			struct sipe_core_private *sipe_private = (struct sipe_core_private *) client->public;
			GHashTableIter all;
			gpointer offered = NULL;
			g_hash_table_iter_init(&all, sipe_private->media_calls);
			g_assert_true(g_hash_table_iter_next(&all, NULL, &offered));
			call_ringing_timeout_cb(sipe_private, offered);
		});
		break;
	case SFB_EV_ASK:
		sfb_ask_reply(client, ev->ptr, true);
		break;
	case SFB_EV_CALL_RECORDING:
		printf("RECORDING %d %s\n", (int) ev->n1, ev->b ? "failed" : "well");
		if (!ev->n1 && !ev->b) {   /* the file is whole by now */
			gchar *wav = NULL;
			gsize size = 0;
			g_assert_true(g_file_get_contents(recording, &wav, &size, NULL));
			g_assert_cmpuint(size, >=, 44);
			g_assert_cmpint(memcmp(wav, "RIFF", 4), ==, 0);
			g_free(wav);
			remove(recording);
		}
		break;
	case SFB_EV_CALL_MUTED:
		printf("MUTED %d\n", (int) ev->n1);
		later(0, ^{ g_assert_true(sfb_backend_media_muted(call)); });
		if (ev->n1) finish();
		else later(1500, ^{
			g_assert_true(sfb_backend_media_muted(call));   /* whatever a presenter does */
			sfb_call_mute(client, call, false);
		});
		break;
	case SFB_EV_CALL_CAMERA:
		printf("CAMERA %d\n", (int) ev->n1);
		break;
	case SFB_EV_CALL_ADDING:
		printf("ADDING %d %s\n", (int) ev->n1, ev->a);
		if (!ev->n1 && refuse)
			later(200, ^{
				struct sipe_core_private *sipe_private = (struct sipe_core_private *) client->public;
				/* the direct call is there and can be extended again */
				g_assert_cmpuint(g_hash_table_size(sipe_private->media_calls), ==, 1);
				g_assert_null(((struct sipe_media_call_private *) direct)->sfb_adding);
				printf("KEPT\n");
				finish();
			});
		break;
	case SFB_EV_CALL_VIDEO:
		if (!camera || call != meeting) break;
		printf("VIDEO %d %d\n", (int) ev->n1, (int) ev->n2);
		if (!ev->n1) finish();
		else later(100, ^{
			struct sipe_media_stream *stream = sipe_core_media_get_stream_by_id(meeting, "video");
			SIPE_MEDIA_STREAM_PRIVATE->established = TRUE;   /* as if ICE had connected */
			sfb_call_conference_video(client, meeting, true);
			later(1000, ^{ meeting = NULL; finish(); });
		});
		break;
	case SFB_EV_NOTIFY_ERROR:
		printf("ERROR %s: %s\n", ev->a, ev->b);
		if (meet && !manage) finish();
		break;
	case SFB_EV_CONF_PLANNED:
		printf("PLANNED %d %s %s %s\n", (int) ev->n1, ev->a ? ev->a : "-", ev->b ? ev->b : "-", ev->c ? ev->c : "-");
		finish();
		break;
	case SFB_EV_CHAT_OPEN:   printf("CHAT open\n"); break;
	case SFB_EV_CHAT_LINK:   printf("LINK %s\n", ev->a); if (!linked) { linked = TRUE; met(); } break;
	case SFB_EV_CHAT_ROLE:
		printf("ROLE %s %d\n", ev->a, (int) ev->n1);
		if (manage && strstr(ev->a, "nna@")) {
			sfb_conf_mute(client, ev->ptr, "anna@example.org");
			sfb_conf_role(client, ev->ptr, "anna@example.org", true);
			sfb_conf_role(client, ev->ptr, "anna@example.org", false);
			sfb_conf_remove(client, ev->ptr, "nobody@example.org");   /* not there */
			sfb_conf_remove(client, ev->ptr, "anna@example.org");
			sfb_conf_lock(client, ev->ptr, true);
		}
		break;
	case SFB_EV_CHAT_LOCKED:
		printf("LOCKED %d\n", (int) ev->n1);
		if (manage && ev->n1) finish();
		break;
	case SFB_EV_CHAT_CLOSED: printf("CHAT closed\n"); break;
	case SFB_EV_LOG: fprintf(stderr, "%s\n", ev->a); break;
	default: break;
	}
	fflush(stdout);
}

int main(int argc, char **argv)
{
	g_assert_cmpint(argc, ==, 3);
	refuse = g_str_equal(argv[2], "refuse");
	leave = g_str_equal(argv[2], "leave");
	follow = g_str_has_prefix(argv[2], "follow");
	cross = g_str_has_prefix(argv[2], "cross");
	theirs = g_str_equal(argv[2], "theirs");
	camera = g_str_has_prefix(argv[2], "camera");
	microphone = g_str_equal(argv[2], "microphone");
	meet = g_str_has_prefix(argv[2], "meet");
	plan = g_str_has_prefix(argv[2], "plan");
	manage = g_str_equal(argv[2], "meet-manage");
	heard = g_str_equal(argv[2], "meet-silent");   /* no audio to wait for */
	file = g_str_has_prefix(argv[2], "file");
	if (file && !g_str_equal(argv[2], "file-late")) sent = argv[0];
	if (g_str_equal(argv[2], "record"))
		recording = g_strdup_printf("%s/bizlink-call-%u.wav", g_get_tmp_dir(), g_random_int());
	const sfb_config config = {
		.signin = "test@example.org", .server = "127.0.0.1", .port = argv[1], .password = "smoke",
		.transport = SFB_TRANSPORT_TCP, .auth = SFB_AUTH_NTLM,
		.debug = g_getenv("ADD_PERSON_DEBUG") != NULL
	};
	const char *error = NULL;
	client = sfb_client_new(&config, event, NULL, &error);
	g_assert_nonnull(client);
	sfb_client_connect(client);
	dispatch_main();
}
