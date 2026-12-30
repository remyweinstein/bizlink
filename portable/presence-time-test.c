/* Since when a contact is away or offline, no sockets. GPLv2+. */
#include <stdio.h>
#include <glib.h>
#include "sfb-private.h"

/* presence-time-answer.c */
struct sipe_core_private;
void presence_contact(struct sipe_core_private *sipe_private, const gchar *uri);
void presence_arrives(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *categories);

#define STATE(availability, attributes) \
	"<category name=\"state\"><state" attributes "><availability>" availability "</availability></state></category>"
#define SINCE " lastActive=\"2026-12-14T06:27:06\""
#define NOTE "<category name=\"note\"><note><body type=\"personal\">Hello</body></note></category>"

#define DEVICE(name) \
	"<category name=\"state\"><state><availability>3500</availability><device>" name "</device></state></category>"

static int failures;
static gchar *mobile;   /* what was last said about the device */

static void event(void *ctx, const sfb_event *ev)
{
	(void) ctx;
	if (ev->kind != SFB_EV_BUDDY_INFO || g_strcmp0(ev->b, "on_mobile")) return;
	g_free(mobile);
	mobile = g_strdup(ev->n1 ? "no device" : ev->c);
}

static void check_device(sfb_client *client, const gchar *what, const gchar *uri, const gchar *categories, const gchar *expected)
{
	g_clear_pointer(&mobile, g_free);
	presence_arrives((struct sipe_core_private *) client->public, uri, categories);
	gboolean ok = !g_strcmp0(mobile, expected);
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	if (!ok) failures++;
}

static void check(sfb_client *client, const gchar *what, const gchar *categories, guint activity, time_t since)
{
	const gchar *uri = "sip:gone@example.org";

	presence_arrives((struct sipe_core_private *) client->public, uri, categories);
	const struct sfb_buddy *b = sipe_backend_buddy_find(client->public, uri, NULL);
	gboolean ok = b && b->activity == activity && b->last_active == since;
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	if (!ok) {
		if (b) printf("  got status %u since %ld\n", b->activity, (long) b->last_active);
		failures++;
	}
}

int main(void)
{
	const sfb_config config = {
		.signin = "test@example.org", .login = "EXAMPLE\\test", .password = "local-test",
		.transport = SFB_TRANSPORT_TLS, .auth = SFB_AUTH_NTLM
	};
	const time_t since = 1797229626;   /* 2026-12-14 06:27:06 UTC */
	sfb_client *client = sfb_client_new(&config, event, NULL, NULL);
	g_assert_nonnull(client);
	sipe_backend_buddy_add(client->public, "sip:gone@example.org", "Gone Person", "One");
	presence_contact((struct sipe_core_private *) client->public, "sip:gone@example.org");

	check(client, "offline since", STATE("18000", SINCE), SIPE_ACTIVITY_OFFLINE, since);
	check(client, "a note alone keeps the time", NOTE, SIPE_ACTIVITY_OFFLINE, since);
	check(client, "available has no time", STATE("3500", ""), SIPE_ACTIVITY_AVAILABLE, 0);
	check(client, "a note does not bring the time back", NOTE, SIPE_ACTIVITY_AVAILABLE, 0);
	check(client, "busy and inactive since", STATE("8000", SINCE), SIPE_ACTIVITY_BUSYIDLE, since);
	check_device(client, "on the phone", "sip:gone@example.org", DEVICE("mobile"), "1");
	check_device(client, "a note says nothing about the device", "sip:gone@example.org", NOTE, NULL);
	check_device(client, "at the computer again", "sip:gone@example.org", DEVICE("computer"), "");
	check_device(client, "no device named", "sip:gone@example.org", STATE("3500", ""), "no device");
	check_device(client, "a person outside the contacts", "sip:far@example.org", DEVICE("Mobile"), "1");
	sfb_client_free(client);
	g_free(mobile);
	return failures ? 1 : 0;
}
