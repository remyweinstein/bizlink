/* The Edge as the media core sees it: relays, the term of their credentials, ports. GPLv2+.
 * The media core is compiled in here, with the backend, the schedule and the SERVICE request of the test. */
#define sipe_backend_media_add_stream  test_add_stream
#define sipe_schedule_seconds          test_schedule_seconds
#define sip_transport_service          test_transport_service
#include "../../vendor/sipe/src/core/sipe-media.c"
#include "csipe.h"
#include <arpa/inet.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

/* sfb-private.h cannot be included next to the core's headers */
dispatch_queue_t sfb_queue(void);
struct sfb_client { struct sipe_core_public *public; /* and more */ };

static struct sipe_core_private *sipe_private;
static guint from, to, term, asked, relays;
static sipe_schedule_action renew;

struct sipe_backend_media_stream *test_add_stream(struct sipe_media_stream *stream, SipeMediaType type,
	SipeIceVersion ice, gboolean initiator, struct sipe_backend_media_relays *with, guint min_port, guint max_port)
{
	(void) stream; (void) type; (void) ice; (void) initiator;
	from = min_port;
	to = max_port;
	relays = ((GPtrArray *) with)->len;
	return NULL;
}

void test_schedule_seconds(struct sipe_core_private *core, const gchar *name, gpointer payload,
	guint seconds, sipe_schedule_action action, GDestroyNotify destroy)
{
	(void) core; (void) name; (void) payload; (void) destroy;
	term = seconds;
	renew = action;
}

struct transaction *test_transport_service(struct sipe_core_private *core, const gchar *uri, const gchar *addheaders,
	const gchar *body, TransCallback callback)
{
	(void) core; (void) uri; (void) addheaders; (void) callback;
	g_assert_nonnull(strstr(body, "<credentialsRequest "));
	asked++;
	return NULL;
}

static void on_core(void (^block)(void)) { dispatch_sync(sfb_queue(), block); }

static const gchar *password = "p";

static void answer(int code, const gchar *user, const gchar *duration, const gchar *ports)
{
	struct sipmsg msg = { .response = code };
	msg.body = g_strdup_printf("<response reasonPhrase=\"OK\"><credentialsResponse><credentials><username>%s</username>"
		"<password>%s</password>%s</credentials><mediaRelayList><mediaRelay><hostName>127.0.0.1</hostName>%s"
		"</mediaRelay></mediaRelayList></credentialsResponse></response>", user, password, duration, ports);
	msg.bodylen = strlen(msg.body);
	term = 0;
	on_core(^{ process_get_av_edge_credentials_response(sipe_private, (struct sipmsg *) &msg, NULL); });
	g_free(msg.body);
	for (int i = 0; i < 100; i++) {   /* the name of the relay is looked up */
		__block gboolean busy = FALSE;
		on_core(^{ for (GSList *l = sipe_private->media_relays; l; l = l->next)
				busy |= ((struct sipe_media_relay *) l->data)->dns_query != NULL; });
		if (!busy) return;
		g_usleep(20000);
	}
	g_assert_not_reached();
}

static void stream(SipeMediaType type)
{
	on_core(^{
		struct sipe_media_call_private *call = g_new0(struct sipe_media_call_private, 1);
		call->sipe_private = sipe_private;
		g_assert_null(sipe_media_stream_add((struct sipe_media_call *) call, "x", type, SIPE_ICE_RFC_5245, TRUE, 0));
		g_free(call);
	});
}

static dispatch_semaphore_t given_up;
static void silent_connected(struct sipe_transport_connection *c) { (void) c; g_assert_not_reached(); }
static void silent_input(struct sipe_transport_connection *c) { (void) c; g_assert_not_reached(); }
static void silent_error(struct sipe_transport_connection *c, const gchar *msg)
{
	(void) c;
	printf("  %s\n", msg);
	dispatch_semaphore_signal(given_up);
}

int main(void)
{
	const sfb_config config = { .signin = "test@example.org", .password = "x",
		.transport = SFB_TRANSPORT_TLS, .auth = SFB_AUTH_NTLM };
	sfb_client *client = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_nonnull(client);
	sipe_private = (struct sipe_core_private *) client->public;
	sipe_private->mras_uri = g_strdup("sip:mras@example.org");

	sipe_private->min_audio_port = 50020; sipe_private->max_audio_port = 50039;
	sipe_private->min_video_port = 58000; sipe_private->max_video_port = 58019;
	stream(SIPE_MEDIA_AUDIO);
	g_assert_true(from == 50020 && to == 50039);
	stream(SIPE_MEDIA_VIDEO);
	g_assert_true(from == 58000 && to == 58019);
	printf("ok: audio and video have ports of their own\n");

	answer(200, "first", "<duration>480</duration>", "<udpPort>3478</udpPort><tcpPort>443</tcpPort>");
	stream(SIPE_MEDIA_AUDIO);
	g_assert_cmpuint(relays, ==, 2);
	g_assert_cmpuint(term, ==, 6 * 3600);
	answer(200, "first", "<duration>60</duration>", "<tcpPort>443</tcpPort>");
	stream(SIPE_MEDIA_AUDIO);
	g_assert_cmpuint(relays, ==, 1);
	g_assert_cmpuint(term, ==, 45 * 60);
	printf("ok: a relay without a UDP port is used\n");

	on_core(^{ renew(sipe_private, NULL); });
	g_assert_cmpuint(asked, ==, 1);
	answer(503, "none", "", "");
	g_assert_cmpstr(sipe_private->media_relay_username, ==, "first");
	stream(SIPE_MEDIA_AUDIO);
	g_assert_true(relays == 1 && term == 600);
	answer(200, "second", "", "<udpPort>3478</udpPort>");
	g_assert_cmpstr(sipe_private->media_relay_username, ==, "second");
	g_assert_cmpuint(term, ==, 6 * 3600);
	printf("ok: the credentials are renewed, a refusal does not take the old ones away\n");

	/* The first name has the form of a real one, its last byte is 0: the Edge refused such a one all morning. */
	static const struct { const gchar *user, *password; } unusable[] = {
		{ "AQAgAAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8gISIjJCUmJygpKissLS4vAA==", "p" },
		{ "YWJj", "YWIA" }, { "YWJj", "ImFi" }, { "YWJj", "YWIi" } };   /* ends in 0, begins and ends with a quote */
	asked = 0;
	for (guint i = 0; i < G_N_ELEMENTS(unusable); i++) {
		password = unusable[i].password;
		answer(200, unusable[i].user, "<duration>480</duration>", "<udpPort>3478</udpPort>");
		g_assert_cmpuint(asked, ==, i + 1);
		g_assert_cmpuint(term, ==, 0);
		g_assert_cmpstr(sipe_private->media_relay_username, ==, "second");
	}
	answer(200, "YWJj", "<duration>480</duration>", "<udpPort>3478</udpPort>");
	g_assert_true(asked == 4 && term == 600);   /* enough for now */
	password = "YQBi";   /* a zero inside does no harm */
	answer(200, "YWJj", "<duration>480</duration>", "<udpPort>3478</udpPort>");
	g_assert_cmpstr(sipe_private->media_relay_username, ==, "YWJj");
	g_assert_cmpstr(sipe_private->media_relay_password, ==, "YQBi");
	g_assert_true(asked == 4 && term == 6 * 3600);
	printf("ok: credentials that libnice would spoil are not used, others are asked for\n");

	/* A host that takes the connection and never speaks, while the server is looked for. */
	struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t size = sizeof address;
	int listener = socket(AF_INET, SOCK_STREAM, 0);
	g_assert_true(!bind(listener, (struct sockaddr *) &address, size) && !listen(listener, 5) &&
		      !getsockname(listener, (struct sockaddr *) &address, &size));
	sipe_connect_setup setup = { SIPE_TRANSPORT_TLS, "127.0.0.1", ntohs(address.sin_port), sipe_private,
				     silent_connected, silent_input, silent_error };
	given_up = dispatch_semaphore_create(0);
	gint64 begin = g_get_monotonic_time();
	on_core(^{ sipe_backend_transport_connect(client->public, &setup); });
	g_assert_false(dispatch_semaphore_wait(given_up, dispatch_time(DISPATCH_TIME_NOW, 12 * NSEC_PER_SEC)));
	g_assert_cmpint(g_get_monotonic_time() - begin, >, 5 * G_USEC_PER_SEC);
	printf("ok: a silent address leaves time for the next ones\n");
	close(listener);
	sfb_client_free(client);
	return 0;
}
