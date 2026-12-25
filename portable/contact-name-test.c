/* The name of a contact from the address book of the server, no sockets. GPLv2+. */
#include <stdio.h>
#include <glib.h>
#include "sfb-private.h"

/* contact-name-answer.c */
struct sipe_core_private;
void address_book_answers(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *found);

static int failures;

/* What the contact list says, what the address book answers, and the name shown. */
static void check(const gchar *what, const gchar *listed, const gchar *found, const gchar *expected)
{
	const sfb_config config = {
		.signin = "test@example.org", .login = "EXAMPLE\\test", .password = "local-test",
		.transport = SFB_TRANSPORT_TLS, .auth = SFB_AUTH_NTLM
	};
	const gchar *uri = "sip:gone@example.org";
	sfb_client *client = sfb_client_new(&config, NULL, NULL, NULL);
	g_assert_nonnull(client);

	/* in two groups */
	sipe_backend_buddy_add(client->public, uri, listed, "One");
	sipe_backend_buddy_add(client->public, uri, listed, "Two");

	address_book_answers((struct sipe_core_private *) client->public, uri, found);

	GSList *all = sipe_backend_buddy_find_all(client->public, uri, NULL);
	gboolean ok = g_slist_length(all) == 2;
	for (GSList *l = all; l; l = l->next) {
		gchar *name = sipe_backend_buddy_get_alias(client->public, l->data);
		if (g_strcmp0(name, expected)) { ok = FALSE; printf("  got '%s'\n", name); }
		g_free(name);
	}
	g_slist_free(all);
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	if (!ok) failures++;
	sfb_client_free(client);
}

int main(void)
{
	check("an address with sip: is replaced", "sip:gone@example.org", " Gone Person ", "Gone Person");
	check("an address without sip: is replaced", "gone@example.org", "Gone Person", "Gone Person");
	check("no name at all", NULL, "Gone Person", "Gone Person");
	check("a name of the contact list stays", "My Courier", "Gone Person", "My Courier");
	check("an empty answer changes nothing", "sip:gone@example.org", "", "sip:gone@example.org");
	return failures ? 1 : 0;
}
