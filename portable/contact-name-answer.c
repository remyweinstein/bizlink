/* An answer of the address book for contact-name-test.c. GPLv2+.
 *
 * Its handler is static, so the source is included; the headers of the core
 * cannot be included twice, so this is a file of its own. */
#include "../vendor/sipe/src/core/sipe-buddy.c"

void address_book_answers(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *found);
void address_book_answers(struct sipe_core_private *sipe_private, const gchar *uri, const gchar *found)
{
	gchar *text = g_strdup_printf(
		"<Envelope><Body><SearchAbEntryResponse><SearchAbEntryResult><Items><AbEntry><Attributes>"
		"<Attribute><Name>msrtcsip-primaryuseraddress</Name><Value>%s</Value></Attribute>"
		"<Attribute><Name>title</Name><Value>Courier</Value></Attribute>"
		"<Attribute><Name>displayname</Name><Value>%s</Value></Attribute>"
		"</Attributes></AbEntry></Items></SearchAbEntryResult></SearchAbEntryResponse></Body></Envelope>",
		uri, found);
	sipe_xml *xml = sipe_xml_parse(text, strlen(text));
	g_assert_nonnull(xml);
	struct ms_dlx_data *mdd = g_new0(struct ms_dlx_data, 1);
	mdd->other = g_strdup(uri);
	mdd->session = sipe_svc_session_start();
	get_photo_ab_entry_response(sipe_private, "https://example.org", text, xml, mdd);
	sipe_xml_free(xml);
	g_free(text);
}
