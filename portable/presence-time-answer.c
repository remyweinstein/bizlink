/* A presence update of the server for presence-time-test.c. GPLv2+.
 *
 * Its handler is static, so the source is included; the headers of the core
 * cannot be included twice, so this is a file of its own. */
#include "../vendor/sipe/src/core/sipe-notify.c"

void presence_contact(struct sipe_core_private *sipe_private, const gchar *uri);
void presence_contact(struct sipe_core_private *sipe_private, const gchar *uri)
{
	SIPE_CORE_PRIVATE_FLAG_SET(OCS2007);
	sipe_buddy_add(sipe_private, uri, NULL, NULL);
}

void presence_arrives(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *categories);
void presence_arrives(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *categories)
{
	gchar *text = g_strdup_printf("<categories uri=\"%s\">%s</categories>", uri, categories);
	process_incoming_notify_rlmi(sipe_private, text, strlen(text));
	g_free(text);
}
