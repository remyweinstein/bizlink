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

static int failures;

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
	sfb_client *client = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_nonnull(client);
	sipe_backend_buddy_add(client->public, "sip:gone@example.org", "Gone Person", "One");
	presence_contact((struct sipe_core_private *) client->public, "sip:gone@example.org");

	check(client, "offline since", STATE("18000", SINCE), SIPE_ACTIVITY_OFFLINE, since);
	check(client, "a note alone keeps the time", NOTE, SIPE_ACTIVITY_OFFLINE, since);
	check(client, "available has no time", STATE("3500", ""), SIPE_ACTIVITY_AVAILABLE, 0);
	check(client, "a note does not bring the time back", NOTE, SIPE_ACTIVITY_AVAILABLE, 0);
	check(client, "busy and inactive since", STATE("8000", SINCE), SIPE_ACTIVITY_BUSYIDLE, since);
	sfb_client_free(client);
	return failures ? 1 : 0;
}
