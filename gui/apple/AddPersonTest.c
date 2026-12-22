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
static gboolean refuse, leave;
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
		g_assert_null(call_private->conference_session->sfb_replaces);
		g_assert_cmpuint(g_hash_table_size(sipe_private->media_calls), ==, 1);
		printf("REPLACED\n");
		finish();
		return;
	}
	sipe_backend_media_accept(call->backend_private, FALSE);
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
			g_free(sipe_private->focus_factory_uri);
			sipe_private->focus_factory_uri = g_strdup("sip:test@example.org;gruu;opaque=app:conf:focusfactory");
			sipe_private->conf_mcu_types = g_slist_append(sipe_private->conf_mcu_types, g_strdup("audio-video"));
			sfb_call_start(client, "sip:anna@example.org", false);
		});
		break;
	case SFB_EV_CALL: {
		gboolean conference = strstr(ev->a, "app:conf:audio-video") != NULL;
		printf("CALL %s %d\n", conference ? "conference" : ev->a, (int) ev->n1);
		if (ev->n1 == SFB_CALL_OUTGOING) {
			if (!conference) direct = call;
			later(50, ^{ answered(call, conference); });
		}
		break;
	}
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
	case SFB_EV_NOTIFY_ERROR:
		printf("ERROR %s: %s\n", ev->a, ev->b);
		break;
	case SFB_EV_CHAT_OPEN:   printf("CHAT open\n"); break;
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
