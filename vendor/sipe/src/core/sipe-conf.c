/**
 * @file sipe-conf.c
 *
 * pidgin-sipe
 *
 * Copyright (C) 2010-2019 SIPE Project <http://sipe.sourceforge.net/>
 * Copyright (C) 2009 pier11 <pier11@operamail.com>
 *
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/**
 * Documentation references:
 *
 * Microsoft DevNet: [MS-CONFIM]: Centralized Conference Control Protocol:
 *                                Instant Messaging Extensions
 *  <http://msdn.microsoft.com/en-us/library/cc431500%28v=office.12%29.aspx>
 *
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <glib.h>

#include "sipe-common.h"
#include "sipmsg.h"
#include "sip-transport.h"
#include "sipe-backend.h"
#include "sipe-buddy.h"
#include "sipe-chat.h"
#include "sipe-conf.h"
#include "sipe-core.h"
#include "sipe-core-private.h"
#include "sipe-appshare.h"
#include "sipe-dialog.h"
#include "sipe-http.h"
#include "sipe-im.h"
#include "sipe-media.h"
#include "sipe-nls.h"
#include "sipe-schedule.h"
#include "sipe-session.h"
#include "sipe-subscriptions.h"
#include "sipe-user.h"
#include "sipe-utils.h"
#include "sipe-xml.h"

/**
 * Invite counterparty to join conference.
 * @param focus_uri (%s)
 * @param subject (%s) of conference
 */
/* SfbMac: what an addConference request leaves for its response */
struct sfb_conf_add {
	gchar *who;
	gboolean audio;
	gchar *replaces; /* Call-ID of the direct call people are added to */
};

#define SIPE_SEND_CONF_INVITE \
"<Conferencing version=\"2.0\">"\
	"<focus-uri>%s</focus-uri>"\
	"<subject>%s</subject>"\
	"<im available=\"true\">"\
		"<first-im/>"\
	"</im>"\
	"%s"\
"</Conferencing>"

static gboolean
sipe_conf_check_for_lync_url(struct sipe_core_private *sipe_private,
			     gchar *uri);

/* SfbMac: see sfb_core_conf_plan() */
void sfb_conf_planned(struct sipe_core_public *sipe_public, gint64 token,
		      const gchar *uri, const gchar *link, const gchar *error);
static void
sfb_conf_plan_done(struct sipe_core_private *sipe_private,
		   struct sip_session *session,
		   const gchar *link, const gchar *error);

static struct transaction *
cccp_request(struct sipe_core_private *sipe_private, const gchar *method,
	     const gchar *with, struct sip_dialog *dialog,
	     TransCallback callback, const gchar *body, ...)
{
	gchar *headers;
	gchar *request;
	gchar *request_body;

	gchar *self = sip_uri_self(sipe_private);

	va_list args;

	struct transaction *trans;

	headers = g_strdup_printf(
		"Supported: ms-sender\r\n"
		"Contact: %s\r\n"
		"Content-Type: application/cccp+xml\r\n",
		sipe_private->contact);

	/* TODO: put request_id to queue to further compare with incoming one */
	request = g_strdup_printf(
		"<?xml version=\"1.0\"?>"
		"<request xmlns=\"urn:ietf:params:xml:ns:cccp\" "
		"xmlns:mscp=\"http://schemas.microsoft.com/rtc/2005/08/cccpextensions\" "
			"C3PVersion=\"1\" "
			"to=\"%s\" "
			"from=\"%s\" "
			"requestId=\"%d\">"
			"%s"
		"</request>",
		with,
		self,
		sipe_private->cccp_request_id++,
		body);
	g_free(self);

	va_start(args, body);
	request_body = g_strdup_vprintf(request, args);
	va_end(args);

	g_free(request);

	trans = sip_transport_request(sipe_private,
				      method,
				      with,
				      with,
				      headers,
				      request_body,
				      dialog,
				      callback);

	g_free(headers);
	g_free(request_body);

	return trans;
}

static gboolean
process_conf_get_capabilities(SIPE_UNUSED_PARAMETER struct sipe_core_private *sipe_private,
			      struct sipmsg *msg,
			      SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	if (msg->response >= 400) {
		SIPE_DEBUG_INFO_NOFORMAT("process_conf_get_capabilities: "
				"getConferencingCapabilities failed.");
		return FALSE;
	}
	if (msg->response == 200) {
		sipe_xml *xn_response = sipe_xml_parse(msg->body, msg->bodylen);
		const sipe_xml *node;
		gchar *default_region;

		if (!sipe_strequal("success", sipe_xml_attribute(xn_response, "code"))) {
			return TRUE;
		}

		node = sipe_xml_child(xn_response, "getConferencingCapabilities/mcu-types/mcuType");
		for (;node; node = sipe_xml_twin(node)) {
			sipe_private->conf_mcu_types =
					g_slist_append(sipe_private->conf_mcu_types,
						       sipe_xml_data(node));
		}

		g_hash_table_remove_all(sipe_private->access_numbers);
		node = sipe_xml_child(xn_response, "getConferencingCapabilities/pstn-bridging/access-numbers/region");
		for (;node; node = sipe_xml_twin(node)) {
			gchar *name = g_strdup(sipe_xml_attribute(node, "name"));
			gchar *number = sipe_xml_data(sipe_xml_child(node, "access-number/number"));
			if (name && number) {
				g_hash_table_insert(sipe_private->access_numbers, name, number);
			}
		}

		node = sipe_xml_child(xn_response, "getConferencingCapabilities/pstn-bridging/access-numbers/default-region");
		default_region = sipe_xml_data(node);
		if (default_region) {
			sipe_private->default_access_number =
					g_hash_table_lookup(sipe_private->access_numbers, default_region);
		}
		g_free(default_region);

		sipe_xml_free(xn_response);
	}

	return TRUE;
}

void
sipe_conf_get_capabilities(struct sipe_core_private *sipe_private)
{
	cccp_request(sipe_private, "SERVICE",
		     sipe_private->focus_factory_uri,
		     NULL,
		     process_conf_get_capabilities,
		     "<getConferencingCapabilities />");
}

gboolean
sipe_conf_supports_mcu_type(struct sipe_core_private *sipe_private,
			    const gchar *type)
{
	return g_slist_find_custom(sipe_private->conf_mcu_types, type,
				   (GCompareFunc)g_strcmp0) != NULL;
}

/**
 * Generates random GUID.
 * This method is borrowed from pidgin's msnutils.c
 */
static char *
rand_guid()
{
	return g_strdup_printf("%4X%4X-%4X-%4X-%4X-%4X%4X%4X",
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111,
			rand() % 0xAAFF + 0x1111);
}

/** Invite us to the focus callback */
static gboolean
process_invite_conf_focus_response(struct sipe_core_private *sipe_private,
				   struct sipmsg *msg,
				   SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	struct sip_session *session = NULL;
	char *focus_uri = sipmsg_parse_to_address(msg);

	session = sipe_session_find_conference(sipe_private, focus_uri);

	if (!session) {
		SIPE_DEBUG_INFO("process_invite_conf_focus_response: unable to find conf session with focus=%s", focus_uri);
		g_free(focus_uri);
		return FALSE;
	}

	if (!session->focus_dialog) {
		SIPE_DEBUG_INFO_NOFORMAT("process_invite_conf_focus_response: session's focus_dialog is NULL");
		g_free(focus_uri);
		return FALSE;
	}

	sipe_dialog_parse(session->focus_dialog, msg, TRUE);

	if (msg->response >= 200) {
		/* send ACK to focus */
		session->focus_dialog->cseq = 0;
		sip_transport_ack(sipe_private, session->focus_dialog);
		session->focus_dialog->outgoing_invite = NULL;
		session->focus_dialog->is_established = TRUE;
	}

	if (msg->response >= 400) {
		gchar *reason = sipmsg_get_ms_diagnostics_reason(msg);

		SIPE_DEBUG_INFO_NOFORMAT("process_invite_conf_focus_response: INVITE response is not 200. Failed to join focus.");
		if (session->sfb_plan) {
			session->focus_dialog->is_established = FALSE;   /* nothing to leave */
			sfb_conf_plan_done(sipe_private, session, NULL, reason ? reason : _("no reason given"));
			g_free(reason);
			g_free(focus_uri);
			return FALSE;
		}
		sipe_backend_notify_error(SIPE_CORE_PUBLIC,
					  _("Failed to join the conference"),
					  reason ? reason : _("no reason given"));
		g_free(reason);

#ifdef HAVE_VV
		if (session->sfb_replaces) {
			gchar *callid = session->sfb_replaces;
			session->sfb_replaces = NULL;
			sfb_media_add_failed(sipe_private, callid, NULL);
			g_free(callid);
		}
#endif
		sipe_session_remove(sipe_private, session);
		g_free(focus_uri);
		return FALSE;
	} else if (msg->response == 200) {
		sipe_xml *xn_response = sipe_xml_parse(msg->body, msg->bodylen);
		const gchar *code = sipe_xml_attribute(xn_response, "code");
		if (sipe_strequal(code, "success")) {
			/* subscribe to focus */
			sipe_subscribe_conference(sipe_private,
						  session->chat_session->id,
						  FALSE);
#ifdef HAVE_VV
			if (session->is_call)
				sipe_core_media_connect_conference(SIPE_CORE_PUBLIC,
								   session->chat_session);
#endif
		}
		sipe_xml_free(xn_response);
	}

	g_free(focus_uri);
	return TRUE;
}

static gchar *
parse_ocs_focus_uri(const gchar *uri)
{
	const gchar *confkey;
	size_t uri_len;

	if (!uri)
		return NULL;

	// URI can have this prefix if it was typed in by the user
	if (g_str_has_prefix(uri, "meet:") || g_str_has_prefix(uri, "conf:")) {
		uri += 5;
	}

	uri_len = strlen(uri);

	if (!uri || !g_str_has_prefix(uri, "sip:") ||
		uri_len == 4 || g_strstr_len(uri, -1, "%")) {
		return NULL;
	}

	confkey = g_strstr_len(uri, -1, "?");
	if (confkey) {
		/* TODO: Investigate how conf-key field should be used,
		 * ignoring for now */
		uri_len = confkey - uri;
	}

	return g_strndup(uri, uri_len);
}

static gchar *
extract_uri_from_html(const gchar *body,
		      const gchar *prefix,
		      guint prefix_skip_chars)
{
	gchar *uri = NULL;
	const gchar *start = g_strstr_len(body, -1, prefix);

	if (start) {
		const gchar *end;

		start += prefix_skip_chars;
		end = strchr(start, '"');

		if (end) {
			gchar *html = g_strndup(start, end - start);

			/* decode HTML entities */
			gchar *html_unescaped = sipe_backend_markup_strip_html(html);
			g_free(html);

			if (!is_empty(html_unescaped)) {
				uri = sipe_utils_uri_unescape(html_unescaped);
			}

			g_free(html_unescaped);
		}
	}

	return uri;
}

static void sipe_conf_lync_url_cb(struct sipe_core_private *sipe_private,
				  guint status,
				  SIPE_UNUSED_PARAMETER GSList *headers,
				  const gchar *body,
				  gpointer callback_data)
{
	gchar *uri = callback_data;

	if (status != (guint) SIPE_HTTP_STATUS_ABORTED) {
		gchar *focus_uri = NULL;

		if (body) {
			/*
			 * Extract focus URI from HTML, e.g.
			 *
			 *  <a ... href="conf&#58;sip&#58;...ABCDEF&#37;3Frequired..." ... >
			 */
			gchar *uri = extract_uri_from_html(body, "href=\"conf", 6);
			focus_uri = parse_ocs_focus_uri(uri);
			g_free(uri);
		}

		if (focus_uri) {
			SIPE_DEBUG_INFO("sipe_conf_lync_url_cb: found focus URI"
					" '%s'", focus_uri);

			sipe_conf_create(sipe_private, NULL, focus_uri);
			g_free(focus_uri);
		} else {
			/*
			 * If present, domainOwnerJoinLauncherUrl redirects to
			 * a page from where we still may extract the focus URI.
			 */
			gchar *launcher_url = NULL;
			static const gchar *launcher_url_prefix[] = {
				"var domainOwnerJoinLauncherUrl = \"",
				"sb-data-domainOwnerJoinLauncherUrl=\"",
				NULL
			};
			const gchar **p;

			SIPE_DEBUG_INFO("sipe_conf_lync_url_cb: no focus URI "
					"found from URL '%s'", uri);

			for (p = launcher_url_prefix; body && !launcher_url && *p; ++p) {
				launcher_url = extract_uri_from_html(body,
								     *p,
								     strlen(*p));
			}

			if (launcher_url &&
			    sipe_conf_check_for_lync_url(sipe_private, launcher_url)) {
				SIPE_DEBUG_INFO("sipe_conf_lync_url_cb: retrying with URL '%s'",
						launcher_url);
				/* Ownership taken by sipe_conf_check_for_lync_url() */
				launcher_url = NULL;
			} else {
				gchar *error;

				error = g_strdup_printf(_("Can't find a conference URI on this page:\n\n%s"),
							uri);

				sipe_backend_notify_error(SIPE_CORE_PUBLIC,
							  _("Failed to join the conference"),
							  error);
				g_free(error);
			}

			g_free(launcher_url);
		}
	}

	g_free(uri);
}

static gboolean sipe_conf_check_for_lync_url(struct sipe_core_private *sipe_private,
					     gchar *uri)
{
	struct sipe_http_request *request;

	if (!(g_str_has_prefix(uri, "https://") ||
	      g_str_has_prefix(uri, "http://")))
		return(FALSE);

	/* URL points to a HTML page with the conference focus URI */
	request = sipe_http_request_get(sipe_private,
					uri,
					NULL,
					sipe_conf_lync_url_cb,
					uri);

	if (request) {
		sfb_http_request_untrusted(request); /* SfbMac: anybody can send a link */
		sipe_http_request_ready(request);
		return(TRUE);
	}

	return(FALSE);
}

static void sipe_conf_uri_error(struct sipe_core_private *sipe_private,
				const gchar *uri)
{
	gchar *error = g_strdup_printf(_("\"%s\" is not a valid conference URI"),
				       uri ? uri : "");
	sipe_backend_notify_error(SIPE_CORE_PUBLIC,
				  _("Failed to join the conference"),
				  error);
	g_free(error);
}

void sipe_core_conf_create(struct sipe_core_public *sipe_public,
			   const gchar *uri,
			   const gchar *organizer,
			   const gchar *meeting_id)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;

	/* SIP URI or HTTP URL */
	if (uri) {
		gchar *uri_ue = sipe_utils_uri_unescape(uri);

		SIPE_DEBUG_INFO("sipe_core_conf_create: URI '%s' unescaped '%s'",
				uri,
				uri_ue ? uri_ue : "<UNDEFINED>");

		/* takes ownership of "uri_ue" if successful */
		if (!sipe_conf_check_for_lync_url(sipe_private, uri_ue)) {
			gchar *focus_uri = parse_ocs_focus_uri(uri_ue);

			if (focus_uri) {
				sipe_conf_create(sipe_private, NULL, focus_uri);
				g_free(focus_uri);
			} else
				sipe_conf_uri_error(sipe_private, uri);

			g_free(uri_ue);
		}

	/* Organizer email and meeting ID */
	} else if (organizer && meeting_id) {
		gchar *tmp = g_strdup_printf("sip:%s;gruu;opaque=app:conf:focus:id:%s",
					     organizer, meeting_id);
		gchar *focus_uri = parse_ocs_focus_uri(tmp);

		SIPE_DEBUG_INFO("sipe_core_conf_create: organizer '%s' meeting ID '%s'",
				organizer,
				meeting_id);

		if (focus_uri) {
			sipe_conf_create(sipe_private, NULL, focus_uri);
			g_free(focus_uri);
		} else
			sipe_conf_uri_error(sipe_private, tmp);
		g_free(tmp);

	} else {
		sipe_backend_notify_error(SIPE_CORE_PUBLIC,
					  _("Failed to join the conference"),
					  _("Incomplete conference information provided"));
	}
}

/* SfbMac: join a meeting by link or focus URI, optionally with its audio */
void sfb_core_conf_join(struct sipe_core_public *sipe_public, const gchar *link, gboolean audio);
void sfb_core_conf_join(struct sipe_core_public *sipe_public, const gchar *link, gboolean audio)
{
	SIPE_CORE_PRIVATE->sfb_conf_with_audio = audio;
	sipe_core_conf_create(sipe_public, link, NULL, NULL);
}

/** Create new session with Focus URI */
struct sip_session *
sipe_conf_create(struct sipe_core_private *sipe_private,
		 struct sipe_chat_session *chat_session,
		 const gchar *focus_uri)
{
	/* addUser request to the focus.
	 *
	 * focus_URI, from, endpoint_GUID
	 */
	static const gchar CCCP_ADD_USER[] =
		"<addUser>"
			"<conferenceKeys confEntity=\"%s\"/>"
			"<ci:user xmlns:ci=\"urn:ietf:params:xml:ns:conference-info\" entity=\"%s\">"
				"<ci:roles>"
					"<ci:entry>attendee</ci:entry>"
				"</ci:roles>"
				"<ci:endpoint entity=\"{%s}\" "
					      "xmlns:msci=\"http://schemas.microsoft.com/rtc/2005/08/confinfoextensions\"/>"
			"</ci:user>"
		"</addUser>";

	gchar *self;
	struct sip_session *session = sipe_session_add_chat(sipe_private,
							    chat_session,
							    FALSE,
							    focus_uri);

	/* SfbMac: "Join meeting" also joins the audio, without asking */
	if (!chat_session && sipe_private->sfb_conf_with_audio) {
		session->is_call = TRUE;
		sipe_private->sfb_conf_with_audio = FALSE;
	}

	session->focus_dialog = g_new0(struct sip_dialog, 1);
	session->focus_dialog->callid = gencallid();
	session->focus_dialog->with = g_strdup(session->chat_session->id);
	session->focus_dialog->endpoint_GUID = rand_guid();
	session->focus_dialog->ourtag = gentag();

	self = sip_uri_self(sipe_private);
	session->focus_dialog->outgoing_invite =
		cccp_request(sipe_private, "INVITE",
			     session->focus_dialog->with, session->focus_dialog,
			     process_invite_conf_focus_response,
			     CCCP_ADD_USER,
			     session->focus_dialog->with, self,
			     session->focus_dialog->endpoint_GUID);

	/* Rejoin existing session? */
	if (chat_session) {
		SIPE_DEBUG_INFO("sipe_conf_create: rejoin '%s' (%s)",
				chat_session->title,
				chat_session->id);
		sipe_backend_chat_rejoin(SIPE_CORE_PUBLIC,
					 chat_session->backend,
					 self,
					 chat_session->title);
	}
	g_free(self);

	return(session);
}

/** Modify User Role */
void
sipe_conf_modify_user_role(struct sipe_core_private *sipe_private,
			   struct sip_session *session,
			   const gchar* who)
{
	/* modifyUserRoles request to the focus. Makes user a leader.
	 *
	 * focus_uri (%s)
	 * who (%s)
	 */
	static const gchar CCCP_MODIFY_USER_ROLES[] =
		"<modifyUserRoles>"
			"<userKeys confEntity=\"%s\" userEntity=\"%s\"/>"
			"<user-roles xmlns=\"urn:ietf:params:xml:ns:conference-info\">"
				"<entry>presenter</entry>"
			"</user-roles>"
		"</modifyUserRoles>";

	if (!session->focus_dialog || !session->focus_dialog->is_established) {
		SIPE_DEBUG_INFO_NOFORMAT("sipe_conf_modify_user_role: no dialog with focus, exiting.");
		return;
	}

	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, NULL,
		     CCCP_MODIFY_USER_ROLES,
		     session->focus_dialog->with, who);
}

/**
 * Check conference lock status
 */
sipe_chat_lock_status sipe_core_chat_lock_status(struct sipe_core_public *sipe_public,
						 struct sipe_chat_session *chat_session)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	sipe_chat_lock_status status = SIPE_CHAT_LOCK_STATUS_NOT_ALLOWED;

	if (chat_session &&
	    (chat_session->type == SIPE_CHAT_TYPE_CONFERENCE)) {
		struct sip_session *session = sipe_session_find_chat(sipe_private,
								     chat_session);
		if (session) {
			gchar *self = sip_uri_self(sipe_private);

			/* Only operators are allowed to change the lock status */
			if (sipe_backend_chat_is_operator(chat_session->backend, self)) {
				status = session->locked ?
					SIPE_CHAT_LOCK_STATUS_LOCKED :
					SIPE_CHAT_LOCK_STATUS_UNLOCKED;
			}

			g_free(self);
		}
	}

	return(status);
}

/**
 * Modify Conference Lock
 * Sends request to Focus.
 * INFO method is a carrier of application/cccp+xml
 */
void
sipe_core_chat_modify_lock(struct sipe_core_public *sipe_public,
			   struct sipe_chat_session *chat_session,
			   const gboolean locked)
{
	/* modifyConferenceLock request to the focus. Locks/unlocks conference.
	 *
	 * focus_uri (%s)
	 * locked (%s) "true" or "false" values applicable
	 */
	static const gchar CCCP_MODIFY_CONFERENCE_LOCK[] =
		"<modifyConferenceLock>"
			"<conferenceKeys confEntity=\"%s\"/>"
			"<locked>%s</locked>"
		"</modifyConferenceLock>";

	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;

	struct sip_session *session = sipe_session_find_chat(sipe_private,
							     chat_session);

	if (!session) return;
	if (!session->focus_dialog || !session->focus_dialog->is_established) {
		SIPE_DEBUG_INFO_NOFORMAT("sipe_conf_modify_conference_lock: no dialog with focus, exiting.");
		return;
	}

	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, NULL,
		     CCCP_MODIFY_CONFERENCE_LOCK,
		     session->focus_dialog->with,
		     locked ? "true" : "false");
}

/** Modify Delete User */
void
sipe_conf_delete_user(struct sipe_core_private *sipe_private,
		      struct sip_session *session,
		      const gchar* who)
{
	/* deleteUser request to the focus. Removes a user from the conference.
	 *
	 * focus_uri (%s)
	 * who (%s)
	 */
	static const gchar CCCP_DELETE_USER[] =
		"<deleteUser>"
			"<userKeys confEntity=\"%s\" userEntity=\"%s\"/>"
		"</deleteUser>";

	if (!session->focus_dialog || !session->focus_dialog->is_established) {
		SIPE_DEBUG_INFO_NOFORMAT("sipe_conf_delete_user: no dialog with focus, exiting.");
		return;
	}

	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, NULL,
		     CCCP_DELETE_USER,
		     session->focus_dialog->with, who);
}

#ifdef HAVE_VV
/*
 * SfbMac: our microphone in the roster of a conference ([MS-CONFAV] 3.2.5.4, 4.3).
 *
 * The server keeps a filter for it: "block" is what the others see as a muted
 * microphone, and nothing of ours is heard. We set it when the user presses the
 * button; a presenter, or the rules of the meeting, may set it too, and then our
 * microphone goes off here as well. It never goes on without the user.
 *
 * One request at a time: the roster repeats every change, and an echo of an older
 * request is not to be taken for somebody else's.
 */
#define SFB_MIC_SECONDS 5

static struct sip_session *
sfb_mic_session(struct sipe_core_private *sipe_private, const gchar *callid)
{
	GSList *entry;
	for (entry = sipe_private->sessions; callid && entry; entry = entry->next) {
		struct sip_session *session = entry->data;
		if (session->focus_dialog &&
		    sipe_strequal(session->focus_dialog->callid, callid))
			return session;
	}
	return NULL;
}

/* The request is answered. failed: the filter is still as it was. */
static void
sfb_mic_settled(struct sipe_core_private *sipe_private,
		struct sip_session *session,
		gboolean failed)
{
	struct sipe_media_call *call = sfb_media_conference_call(sipe_private, session);
	gboolean asked = session->sfb_mic_asked;

	session->sfb_mic_pending = session->sfb_mic_asked = FALSE;
	if (!failed) session->sfb_mic_blocked = session->sfb_mic_sent;
	SIPE_DEBUG_INFO("sfb_mic_settled: microphone %s%s",
			session->sfb_mic_blocked ? "blocked" : "open",
			failed ? ", the request has failed" : "");
	if (asked)
		sfb_conf_mic_changed(sipe_private, session);   /* pressed again meanwhile */
	else if (call && session->sfb_mic_blocked && !sfb_backend_media_muted(call))
		sfb_backend_media_mute(call, TRUE);   /* we may not speak: the button says so */
}

static void
sfb_mic_timeout_cb(struct sipe_core_private *sipe_private, gpointer data)
{
	struct sip_session *session = sfb_mic_session(sipe_private, data);
	/* a server that tells of no filters has done it, as far as we know */
	if (session && session->sfb_mic_pending)
		sfb_mic_settled(sipe_private, session, session->sfb_mic_told);
}

static gboolean
sfb_mic_response(struct sipe_core_private *sipe_private,
		 struct sipmsg *msg,
		 SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	struct sip_session *session = sfb_mic_session(sipe_private,
						      sipmsg_find_call_id_header(msg));
	gboolean failed = msg->response >= 300;

	if (!failed && msg->bodylen) {
		sipe_xml *xml = sipe_xml_parse(msg->body, msg->bodylen);
		const gchar *code = sipe_xml_attribute(xml, "code");
		failed = code && !sipe_strequal(code, "success") && !sipe_strequal(code, "pending");
		sipe_xml_free(xml);
	}
	/* a success is seen in the roster */
	if (failed && session && session->sfb_mic_pending)
		sfb_mic_settled(sipe_private, session, TRUE);
	return TRUE;
}

static void
sfb_mic_send(struct sipe_core_private *sipe_private,
	     struct sip_session *session,
	     gboolean is_muted)
{
	// See [MS-CONFAV] 3.2.5.4 and 4.3
	static const gchar CCCP_MODIFY_ENDPOINT_MEDIA[] =
		"<modifyEndpointMedia mscp:mcuUri=\"%s\""
		" xmlns:mscp=\"http://schemas.microsoft.com/rtc/2005/08/cccpextensions\">"
			"<mediaKeys confEntity=\"%s\" userEntity=\"%s\""
			" endpointEntity=\"%s\" mediaId=\"%d\"/>"
			"<ci:media"
			" xmlns:ci=\"urn:ietf:params:xml:ns:conference-info\" id=\"%d\">"
				"<ci:type>audio</ci:type>"
				"<ci:status>%s</ci:status>"
				"<media-ingress-filter"
				" xmlns=\"http://schemas.microsoft.com/rtc/2005/08/confinfoextensions\">"
					"%s"
				"</media-ingress-filter>"
			"</ci:media>"
		"</modifyEndpointMedia>";
	gchar *mcu_uri, *self, *key;

	if (!session->focus_dialog || !session->focus_dialog->is_established) return;

	mcu_uri = sipe_conf_build_uri(session->focus_dialog->with, "audio-video");
	self = sip_uri_self(sipe_private);
	session->sfb_mic_pending = TRUE;
	session->sfb_mic_sent = is_muted;
	key = g_strdup_printf("<+sfb-mic><%s>", session->focus_dialog->callid);
	sipe_schedule_seconds(sipe_private, key, g_strdup(session->focus_dialog->callid),
			      SFB_MIC_SECONDS, sfb_mic_timeout_cb, g_free);
	g_free(key);

	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, sfb_mic_response,
		     CCCP_MODIFY_ENDPOINT_MEDIA,
		     mcu_uri, session->focus_dialog->with, self,
		     session->audio_video_entity,
		     session->audio_media_id, session->audio_media_id,
		     is_muted ? "recvonly" : "sendrecv",
		     is_muted ? "block" : "unblock");

	g_free(mcu_uri);
	g_free(self);
}

void
sfb_conf_mic_changed(struct sipe_core_private *sipe_private,
		     struct sip_session *session)
{
	struct sipe_media_call *call = sfb_media_conference_call(sipe_private, session);
	gboolean muted;

	/* before we are in the roster nothing can be said: see sfb_mic_of_roster() */
	if (!call || !session->sfb_mic_known) return;
	if (session->sfb_mic_pending) {
		session->sfb_mic_asked = TRUE;
		return;
	}
	muted = sfb_backend_media_muted(call);
	if (muted != session->sfb_mic_blocked)
		sfb_mic_send(sipe_private, session, muted);
}

void
sfb_conf_mic_reset(struct sipe_core_private *sipe_private,
		   struct sip_session *session)
{
	if (session->focus_dialog) {
		gchar *key = g_strdup_printf("<+sfb-mic><%s>", session->focus_dialog->callid);
		sipe_schedule_cancel(sipe_private, key);
		g_free(key);
	}
	session->sfb_mic_known = session->sfb_mic_told = session->sfb_mic_blocked =
		session->sfb_mic_pending = session->sfb_mic_asked = FALSE;
}
#endif

/*
 * SfbMac: what a presenter does with the others in a meeting. The server decides:
 * a success is seen in the roster, a refusal is told to the user.
 */
struct sfb_person {
	gchar *uri;      /* as the server writes it */
	GSList *mics;    /* struct sfb_person_mic: one for each device with audio */
};

struct sfb_person_mic {
	gchar *entity;
	guint id;
	gboolean blocked;
};

static void
sfb_person_mic_free(gpointer data)
{
	struct sfb_person_mic *mic = data;
	g_free(mic->entity);
	g_free(mic);
}

static void
sfb_person_free(gpointer data)
{
	struct sfb_person *person = data;
	g_slist_free_full(person->mics, sfb_person_mic_free);
	g_free(person->uri);
	g_free(person);
}

static gboolean
sfb_conf_manage_response(struct sipe_core_private *sipe_private,
			 struct sipmsg *msg,
			 SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	gboolean failed = msg->response >= 300, forbidden = msg->response == 403;

	if (!failed && msg->bodylen) {
		sipe_xml *xml = sipe_xml_parse(msg->body, msg->bodylen);
		const gchar *code = sipe_xml_attribute(xml, "code");
		failed = code && !sipe_strequal(code, "success") && !sipe_strequal(code, "pending");
		forbidden = sipe_strequal(code, "unauthorized");
		sipe_xml_free(xml);
	}
	if (failed) {
		gchar *reason = sipmsg_get_ms_diagnostics_reason(msg);
		sipe_backend_notify_error(SIPE_CORE_PUBLIC, _("The meeting was not changed"),
					  forbidden ? _("You are not allowed to do this in the meeting.") :
					  reason ? reason : _("no reason given"));
		g_free(reason);
	}
	return TRUE;
}

/* The session of a meeting that can be managed, or NULL */
static struct sip_session *
sfb_conf_managed(struct sipe_core_private *sipe_private,
		 struct sipe_chat_session *chat_session)
{
	struct sip_session *session = chat_session ?
		sipe_session_find_chat(sipe_private, chat_session) : NULL;
	return session && session->focus_dialog && session->focus_dialog->is_established ?
		session : NULL;
}

static struct sfb_person *
sfb_conf_person(struct sip_session *session, const gchar *who)
{
	gchar *key = g_ascii_strdown(who, -1);
	struct sfb_person *person = session->sfb_people ?
		g_hash_table_lookup(session->sfb_people, key) : NULL;
	g_free(key);
	return person;
}

/* Turns the microphones of a person off; they can turn them on again themselves. */
void sfb_core_conf_mute(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who);
void sfb_core_conf_mute(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who)
{
	// See [MS-CONFAV] 3.2.5.4 and 4.3
	static const gchar CCCP_MUTE[] =
		"<modifyEndpointMedia mscp:mcuUri=\"%s\""
		" xmlns:mscp=\"http://schemas.microsoft.com/rtc/2005/08/cccpextensions\">"
			"<mediaKeys confEntity=\"%s\" userEntity=\"%s\""
			" endpointEntity=\"%s\" mediaId=\"%u\"/>"
			"<ci:media"
			" xmlns:ci=\"urn:ietf:params:xml:ns:conference-info\" id=\"%u\">"
				"<ci:type>audio</ci:type>"
				"<ci:status>recvonly</ci:status>"
				"<media-ingress-filter"
				" xmlns=\"http://schemas.microsoft.com/rtc/2005/08/confinfoextensions\">"
					"block"
				"</media-ingress-filter>"
			"</ci:media>"
		"</modifyEndpointMedia>";
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sfb_conf_managed(sipe_private, chat_session);
	struct sfb_person *person = session ? sfb_conf_person(session, who) : NULL;
	gchar *mcu_uri, *uri;
	GSList *entry;

	if (!person) return;
	mcu_uri = sipe_conf_build_uri(session->focus_dialog->with, "audio-video");
	uri = g_markup_escape_text(person->uri, -1);
	for (entry = person->mics; entry; entry = entry->next) {
		struct sfb_person_mic *mic = entry->data;
		gchar *entity;
		if (mic->blocked) continue;
		entity = g_markup_escape_text(mic->entity, -1);
		cccp_request(sipe_private, "INFO", session->focus_dialog->with,
			     session->focus_dialog, sfb_conf_manage_response,
			     CCCP_MUTE,
			     mcu_uri, session->focus_dialog->with, uri,
			     entity, mic->id, mic->id);
		g_free(entity);
	}
	g_free(uri);
	g_free(mcu_uri);
}

void sfb_core_conf_role(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who, gboolean presenter);
void sfb_core_conf_role(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, const gchar *who, gboolean presenter)
{
	static const gchar CCCP_ROLE[] =
		"<modifyUserRoles>"
			"<userKeys confEntity=\"%s\" userEntity=\"%s\"/>"
			"<user-roles xmlns=\"urn:ietf:params:xml:ns:conference-info\">"
				"<entry>%s</entry>"
			"</user-roles>"
		"</modifyUserRoles>";
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sfb_conf_managed(sipe_private, chat_session);
	struct sfb_person *person = session ? sfb_conf_person(session, who) : NULL;
	gchar *uri;

	if (!person) return;
	uri = g_markup_escape_text(person->uri, -1);
	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, sfb_conf_manage_response,
		     CCCP_ROLE, session->focus_dialog->with, uri,
		     presenter ? "presenter" : "attendee");
	g_free(uri);
}

void sfb_core_conf_remove(struct sipe_core_public *sipe_public,
			  struct sipe_chat_session *chat_session, const gchar *who);
void sfb_core_conf_remove(struct sipe_core_public *sipe_public,
			  struct sipe_chat_session *chat_session, const gchar *who)
{
	static const gchar CCCP_REMOVE[] =
		"<deleteUser>"
			"<userKeys confEntity=\"%s\" userEntity=\"%s\"/>"
		"</deleteUser>";
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sfb_conf_managed(sipe_private, chat_session);
	struct sfb_person *person = session ? sfb_conf_person(session, who) : NULL;
	gchar *uri;

	if (!person) return;
	uri = g_markup_escape_text(person->uri, -1);
	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, sfb_conf_manage_response,
		     CCCP_REMOVE, session->focus_dialog->with, uri);
	g_free(uri);
}

void sfb_core_conf_lock(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, gboolean locked);
void sfb_core_conf_lock(struct sipe_core_public *sipe_public,
			struct sipe_chat_session *chat_session, gboolean locked)
{
	static const gchar CCCP_LOCK[] =
		"<modifyConferenceLock>"
			"<conferenceKeys confEntity=\"%s\"/>"
			"<locked>%s</locked>"
		"</modifyConferenceLock>";
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sfb_conf_managed(sipe_private, chat_session);

	if (!session) return;
	cccp_request(sipe_private, "INFO", session->focus_dialog->with,
		     session->focus_dialog, sfb_conf_manage_response,
		     CCCP_LOCK, session->focus_dialog->with, locked ? "true" : "false");
}

/** Invite counterparty to join conference callback */
static gboolean
process_invite_conf_response(struct sipe_core_private *sipe_private,
			     struct sipmsg *msg,
			     SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	struct sip_dialog *dialog = g_new0(struct sip_dialog, 1);

	dialog->callid = g_strdup(sipmsg_find_call_id_header(msg));
	dialog->cseq = sipmsg_parse_cseq(msg);
	dialog->with = sipmsg_parse_to_address(msg);
	sipe_dialog_parse(dialog, msg, TRUE);

	if (msg->response >= 200) {
		/* send ACK to counterparty */
		dialog->cseq--;
		sip_transport_ack(sipe_private, dialog);
		dialog->outgoing_invite = NULL;
		dialog->is_established = TRUE;
	}

	if (msg->response >= 400) {
		SIPE_DEBUG_INFO("process_invite_conf_response: INVITE response is not 200. Failed to invite %s.", dialog->with);
		/* SfbMac: say so, else one waits for a person who never comes */
		{
			gchar *text = g_strdup_printf("%s declined the invitation or is unavailable",
						      sipe_get_no_sip_uri(dialog->with));
			sipe_backend_notify_error(SIPE_CORE_PUBLIC, "Invitation", text);
			g_free(text);
		}
		sipe_dialog_free(dialog);
		return FALSE;
	}

	if (msg->response >= 200) {
		struct sip_session *session = sipe_session_find_im(sipe_private, dialog->with);
		struct sip_dialog *im_dialog = sipe_dialog_find(session, dialog->with);

		/* close IM session to counterparty */
		if (im_dialog) {
			sip_transport_bye(sipe_private, im_dialog);
			sipe_dialog_remove(session, dialog->with);
		}
	}

	sipe_dialog_free(dialog);
	return TRUE;
}

/**
 * Invites counterparty to join conference.
 */
void
sipe_invite_conf(struct sipe_core_private *sipe_private,
		 struct sip_session *session,
		 const gchar* who)
{
	gchar *hdr;
	gchar *contact;
	gchar *body;
	struct sip_dialog *dialog = NULL;

	/* It will be short lived special dialog.
	 * Will not be stored in session.
	 */
	dialog = g_new0(struct sip_dialog, 1);
	dialog->callid = gencallid();
	dialog->with = g_strdup(who);
	dialog->ourtag = gentag();

	contact = get_contact(sipe_private);
	hdr = g_strdup_printf(
		"Supported: ms-sender\r\n"
		"Contact: %s\r\n"
		"Content-Type: application/ms-conf-invite+xml\r\n",
		contact);
	g_free(contact);

	body = g_strdup_printf(
		SIPE_SEND_CONF_INVITE,
		session->chat_session->id,
		session->subject ? session->subject : "",
		/* SfbMac: a call started in a new conversation rings the invitee */
		session->is_call ? "<audio available=\"true\"/>" : ""
		);

	sip_transport_invite(sipe_private,
			     hdr,
			     body,
			     dialog,
			     process_invite_conf_response);

	sipe_dialog_free(dialog);
	g_free(body);
	g_free(hdr);
}

/* SfbMac: a meeting with nobody invited yet, from sfb_core_conf_new() */
static gboolean
sfb_conf_add_is_meeting(const struct transaction *trans)
{
	const struct sfb_conf_add *add = trans->payload ? trans->payload->data : NULL;
	return add && !add->who && !add->replaces;
}

static void
sfb_conf_new_failed(struct sipe_core_private *sipe_private, const gchar *reason)
{
	sipe_backend_notify_error(SIPE_CORE_PUBLIC, _("Could not start the meeting"),
				  reason ? reason : _("no reason given"));
}

/** Create conference callback */
static gboolean
process_conf_add_response(struct sipe_core_private *sipe_private,
			  struct sipmsg *msg,
			  struct transaction *trans)
{
	if (msg->response >= 400) {
		SIPE_DEBUG_INFO_NOFORMAT("process_conf_add_response: SERVICE response is not 200. Failed to create conference.");
		/* @TODO notify user of failure to create conference */
		if (sfb_conf_add_is_meeting(trans)) {
			gchar *reason = sipmsg_get_ms_diagnostics_reason(msg);
			sfb_conf_new_failed(sipe_private, reason);
			g_free(reason);
		} else if (trans->payload && ((struct sfb_conf_add *) trans->payload->data)->replaces) {
#ifdef HAVE_VV
			gchar *reason = sipmsg_get_ms_diagnostics_reason(msg);
			sfb_media_add_failed(sipe_private,
					     ((struct sfb_conf_add *) trans->payload->data)->replaces,
					     reason);
			g_free(reason);
#endif
		} else if (trans->payload && ((struct sfb_conf_add *) trans->payload->data)->audio)
			sipe_backend_notify_error(SIPE_CORE_PUBLIC, _("Unable to establish a call"),
						  _("Failed to create the conversation for the call."));
		return FALSE;
	}
	if (msg->response == 200) {
		sipe_xml *xn_response = sipe_xml_parse(msg->body, msg->bodylen);
		if (sipe_strequal("success", sipe_xml_attribute(xn_response, "code")))
		{
			struct sfb_conf_add *add = trans->payload->data;
			gchar *who = add->who;
			const sipe_xml *xn_conference_info = sipe_xml_child(xn_response, "addConference/conference-info");
			struct sip_session *session;
#ifdef HAVE_VV
			/* the direct call has ended meanwhile: nothing to add to */
			if (add->replaces && !sfb_media_is_adding(sipe_private, add->replaces)) {
				sipe_xml_free(xn_response);
				return TRUE;
			}
#endif
			/* SfbMac: joins the new conversation's audio as soon as it is in */
			sipe_private->sfb_conf_with_audio = add->audio;
			session = sipe_conf_create(sipe_private,
								       NULL,
								       sipe_xml_attribute(xn_conference_info,
											  "entity"));

			SIPE_DEBUG_INFO("process_conf_add_response: session->focus_uri=%s",
					session->chat_session->id);

			if (add->replaces)
				/* invited once our audio is there: sfb_media_take_over() */
				session->sfb_replaces = g_strdup(add->replaces);
			else if (add->audio)
				/* invited once the A/V MCU answers: sfb_conf_call_result() */
				session->sfb_call_with = g_strdup(who);
			else if (who)
				session->pending_invite_queue = sipe_utils_slist_insert_unique_sorted(session->pending_invite_queue,
												      g_strdup(who),
												      (GCompareFunc)strcmp,
												      g_free);
		}
#ifdef HAVE_VV
		else if (trans->payload && ((struct sfb_conf_add *) trans->payload->data)->replaces)
			sfb_media_add_failed(sipe_private,
					     ((struct sfb_conf_add *) trans->payload->data)->replaces,
					     NULL);
#endif
		else if (sfb_conf_add_is_meeting(trans))
			sfb_conf_new_failed(sipe_private, NULL);
		sipe_xml_free(xn_response);
	}

	return TRUE;
}

static void
sfb_conf_add_free(gpointer data)
{
	struct sfb_conf_add *add = data;
	g_free(add->who);
	g_free(add->replaces);
	g_free(add);
}

static void
sfb_conf_add(struct sipe_core_private *sipe_private,
	     const gchar* who, gboolean audio, const gchar *replaces);

/**
 * Creates conference.
 */
void
sipe_conf_add(struct sipe_core_private *sipe_private,
	      const gchar* who)
{
	sfb_conf_add(sipe_private, who, FALSE, NULL);
}

/* SfbMac: a call in a new conversation with `who`, never in an old one */
void sfb_core_conf_call(struct sipe_core_public *sipe_public, const gchar *who);
void sfb_core_conf_call(struct sipe_core_public *sipe_public, const gchar *who)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
#ifdef HAVE_VV
	/* Conversations are conferences: OCS 2007 or later, with an A/V MCU.
	 * Without one the call goes straight to the person, as before. */
	if (!SIPE_CORE_PRIVATE_FLAG_IS(OCS2007) || !sipe_private->focus_factory_uri ||
	    !sipe_conf_supports_mcu_type(sipe_private, "audio-video")) {
		sipe_core_media_initiate_call(sipe_public, who, FALSE);
		return;
	}
#endif
	sfb_conf_add(sipe_private, who, TRUE, NULL);
}

/* SfbMac: "Meet Now": a new meeting we are alone in, optionally with its audio */
void sfb_core_conf_new(struct sipe_core_public *sipe_public, gboolean audio);
void sfb_core_conf_new(struct sipe_core_public *sipe_public, gboolean audio)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	if (!SIPE_CORE_PRIVATE_FLAG_IS(OCS2007) || !sipe_private->focus_factory_uri) {
		sfb_conf_new_failed(sipe_private,
				    _("Conference calls are not supported on this server."));
		return;
	}
	sfb_conf_add(sipe_private, NULL,
		     audio && sipe_conf_supports_mcu_type(sipe_private, "audio-video"), NULL);
}

gboolean
sfb_conf_add_for_call(struct sipe_core_private *sipe_private,
		      const gchar *callid)
{
#ifdef HAVE_VV
	if (!SIPE_CORE_PRIVATE_FLAG_IS(OCS2007) || !sipe_private->focus_factory_uri ||
	    !sipe_conf_supports_mcu_type(sipe_private, "audio-video"))
		return FALSE;
	sfb_conf_add(sipe_private, NULL, TRUE, callid);
	return TRUE;
#else
	(void) sipe_private; (void) callid;
	return FALSE;
#endif
}

/* SfbMac: the A/V MCU answered the INVITE to `av_uri`. If that is the audio
 * of a call in a new conversation, invite the person now: as a call when our
 * audio joined, else only to the chat. On failure the person is returned
 * (caller frees) to be called directly instead. */
gchar *
sfb_conf_call_result(struct sipe_core_private *sipe_private,
		     const gchar *av_uri, gboolean joined)
{
	GSList *entry;

	if (!av_uri) return NULL;
	for (entry = sipe_private->sessions; entry; entry = entry->next) {
		struct sip_session *session = entry->data;
		gchar *uri, *who;
		gboolean match;

		if (!session->sfb_call_with || !session->chat_session ||
		    !session->chat_session->id)
			continue;
		uri = sipe_conf_build_uri(session->chat_session->id, "audio-video");
		match = uri && g_ascii_strcasecmp(uri, av_uri) == 0;
		g_free(uri);
		if (!match) continue;

		who = session->sfb_call_with;
		session->sfb_call_with = NULL;
		SIPE_DEBUG_INFO("sfb_conf_call_result: %s audio %s, inviting %s",
				av_uri, joined ? "joined" : "refused", who);
		/* no <audio available="true"/> in the invitation without audio */
		if (!joined) session->is_call = FALSE;
		session->pending_invite_queue = sipe_utils_slist_insert_unique_sorted(session->pending_invite_queue,
										      g_strdup(who),
										      (GCompareFunc)strcmp,
										      g_free);
		sipe_process_pending_invite_queue(sipe_private, session);
		if (joined) {
			g_free(who);
			return NULL;
		}
		return who;
	}
	return NULL;
}

/* SfbMac: what a new conference can have, of what the server has */
static gchar *
sfb_conf_new_view(struct sipe_core_private *sipe_private)
{
	static const gchar *DESIRED_MCU_TYPES[] = {
		"chat",
#ifdef HAVE_VV
		"audio-video",
		/* SfbMac: VbSS sharing works without HAVE_APPSHARE (RDP) */
		"applicationsharing",
		"data-conf",
#endif
		NULL
	};
	GString *conference_view = g_string_new("");
	const gchar **type;

	for (type = DESIRED_MCU_TYPES; *type; ++type ) {
		if (sipe_conf_supports_mcu_type(sipe_private, *type)) {
			g_string_append(conference_view, "<msci:entity-view entity=\"");
			g_string_append(conference_view, *type);
			g_string_append(conference_view, "\"/>");
		}
	}
	return g_string_free(conference_view, FALSE);
}

/* SfbMac: an 8-character ID as Lync 2010+ clients make for Meet Now
 * (the 32-hex OCS 2007 form got 3110 "MCU rejected addConference" from
 * the A/V MCU of a Skype for Business 2015 pool) */
static gchar *
sfb_conf_new_id(void)
{
	static const gchar alphabet[] = "BCDFGHJKLMNPQRSTVWXZ23456789";
	gchar id[9];
	guint i;

	for (i = 0; i < 8; i++)
		id[i] = alphabet[g_random_int_range(0, sizeof alphabet - 1)];
	id[8] = '\0';
	return g_strdup(id);
}

/* SfbMac: a meeting for later. The web address is not in the answers of the focus
 * factory (Skype for Business 2015, getConference included): only the focus tells it,
 * to those who are in. So we enter the new meeting, without a chat or a call, and
 * leave with the first description of it. */
#define SFB_CONF_PLAN_SECONDS 20

static void
sfb_conf_plan_key(const struct sip_session *session, gchar **key)
{
	*key = g_strdup_printf("<+sfb-conf-plan><%s>", session->chat_session->id);
}

static void
sfb_conf_plan_done(struct sipe_core_private *sipe_private,
		   struct sip_session *session,
		   const gchar *link, const gchar *error)
{
	gchar *key;

	sfb_conf_plan_key(session, &key);
	sipe_schedule_cancel(sipe_private, key);
	g_free(key);
	sfb_conf_planned(SIPE_CORE_PUBLIC, session->sfb_plan_token,
			 error ? NULL : session->chat_session->id, link, error);
	if (session->focus_dialog && session->focus_dialog->is_established)
		conf_session_close(sipe_private, session);
	sipe_session_remove(sipe_private, session);
}

static void
sfb_conf_plan_timeout(struct sipe_core_private *sipe_private, gpointer data)
{
	struct sip_session *session = sipe_session_find_conference(sipe_private, data);
	if (session && session->sfb_plan)
		sfb_conf_plan_done(sipe_private, session, NULL, NULL);
}

static gboolean
sfb_conf_plan_response(struct sipe_core_private *sipe_private,
		       struct sipmsg *msg,
		       struct transaction *trans)
{
	const gint64 token = *(gint64 *) trans->payload->data;
	sipe_xml *xml;
	const sipe_xml *answer;
	const gchar *uri;

	if (msg->response < 200) return TRUE;

	xml = msg->bodylen ? sipe_xml_parse(msg->body, msg->bodylen) : NULL;
	answer = sipe_xml_child(xml, "addConference");
	uri = sipe_xml_attribute(sipe_xml_child(answer, "conference-info"), "entity");
	if (msg->response >= 300 || is_empty(uri) ||
	    !sipe_strequal("success", sipe_xml_attribute(xml, "code"))) {
		gchar *reason = sipmsg_get_ms_diagnostics_reason(msg);
		if (!reason) reason = g_strdup(sipe_xml_attribute(answer, "reason"));
		SIPE_DEBUG_INFO("sfb_conf_plan_response: failed (%d): %s",
				msg->response, reason ? reason : "");
		sfb_conf_planned(SIPE_CORE_PUBLIC, token, NULL, NULL,
				 reason ? reason : _("no reason given"));
		g_free(reason);
	} else {
		/* that is for a meeting the user is joining at the same time */
		const gboolean with_audio = sipe_private->sfb_conf_with_audio;
		struct sip_session *session;
		gchar *key;

		sipe_private->sfb_conf_with_audio = FALSE;
		session = sipe_conf_create(sipe_private, NULL, uri);
		sipe_private->sfb_conf_with_audio = with_audio;
		session->sfb_plan = TRUE;
		session->sfb_plan_token = token;
		sfb_conf_plan_key(session, &key);
		sipe_schedule_seconds(sipe_private, key, g_strdup(session->chat_session->id),
				      SFB_CONF_PLAN_SECONDS, sfb_conf_plan_timeout, g_free);
		g_free(key);
	}
	sipe_xml_free(xml);
	return TRUE;
}

void sfb_core_conf_plan(struct sipe_core_public *sipe_public, const gchar *subject,
			gint64 expires, gint64 token);
void sfb_core_conf_plan(struct sipe_core_public *sipe_public, const gchar *subject,
			gint64 expires, gint64 token)
{
	/* [MS-CONFPRO] 4.2: as a scheduled meeting; people of the organization present */
	static const gchar CCCP_PLAN_CONFERENCE[] =
		"<addConference>"
			"<ci:conference-info xmlns:ci=\"urn:ietf:params:xml:ns:conference-info\" "
					     "entity=\"\" "
					     "xmlns:msci=\"http://schemas.microsoft.com/rtc/2005/08/confinfoextensions\">"
				"<ci:conference-description>"
					"<ci:subject>%s</ci:subject>"
					"<msci:conference-id>%s</msci:conference-id>"
					"<msci:expiry-time>%s</msci:expiry-time>"
					"<msci:admission-policy>openAuthenticated</msci:admission-policy>"
					"<cis:separator xmlns:cis=\"urn:ietf:params:xml:ns:conference-info-separator\"/>"
					"<msci:pstn-access/>"
					"<cis:separator xmlns:cis=\"urn:ietf:params:xml:ns:conference-info-separator\"/>"
					"<msci:autopromote>32768</msci:autopromote>"
					"<msci:pstn-lobby-bypass>true</msci:pstn-lobby-bypass>"
				"</ci:conference-description>"
				"<ci:conference-state>"
					"<ci:locked>false</ci:locked>"
				"</ci:conference-state>"
				"<msci:conference-view>%s</msci:conference-view>"
			"</ci:conference-info>"
		"</addConference>";
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct transaction *trans;
	gchar *id, *title, *until, *view;

	if (!SIPE_CORE_PRIVATE_FLAG_IS(OCS2007) || !sipe_private->focus_factory_uri) {
		sfb_conf_planned(sipe_public, token, NULL, NULL,
				 _("Conference calls are not supported on this server."));
		return;
	}
	id = sfb_conf_new_id();
	title = g_markup_escape_text(subject ? subject : "", -1);
	until = sipe_utils_time_to_str((time_t) expires);
	view = sfb_conf_new_view(sipe_private);
	trans = cccp_request(sipe_private, "SERVICE", sipe_private->focus_factory_uri,
			     NULL, sfb_conf_plan_response,
			     CCCP_PLAN_CONFERENCE, title, id, until, view);
	if (trans) {
		trans->payload = g_new0(struct transaction_payload, 1);
		trans->payload->destroy = g_free;
		trans->payload->data = g_new(gint64, 1);
		*(gint64 *) trans->payload->data = token;
	} else
		sfb_conf_planned(sipe_public, token, NULL, NULL, _("no reason given"));
	g_free(view);
	g_free(until);
	g_free(title);
	g_free(id);
}

static void
sfb_conf_add(struct sipe_core_private *sipe_private,
	     const gchar* who, gboolean audio, const gchar *replaces)
{
	gchar *conference_id;
	struct transaction *trans;

	/* addConference request to the focus factory.
	 *
	 * conference_id	(%s) Ex.: 8386E6AEAAA41E4AA6627BA76D43B6D1
	 * conference_view	(%s) Ex.: <msci:entity-view entity="chat"/>
	 */
	static const gchar CCCP_ADD_CONFERENCE[] =
		"<addConference>"
			"<ci:conference-info xmlns:ci=\"urn:ietf:params:xml:ns:conference-info\" "
					     "entity=\"\" "
					     "xmlns:msci=\"http://schemas.microsoft.com/rtc/2005/08/confinfoextensions\">"
				/* SfbMac: as Lync's own "Meet Now" ([MS-CONFPRO] 4.1):
				 * no subject or expiry, PSTN access block, autopromote,
				 * explicit unlocked state */
				"<ci:conference-description>"
					"<msci:conference-id>%s</msci:conference-id>"
					"<msci:admission-policy>openAuthenticated</msci:admission-policy>"
					"<cis:separator xmlns:cis=\"urn:ietf:params:xml:ns:conference-info-separator\"/>"
					"<msci:pstn-access/>"
					"<cis:separator xmlns:cis=\"urn:ietf:params:xml:ns:conference-info-separator\"/>"
					"<msci:autopromote>2147483648</msci:autopromote>"
					"<msci:pstn-lobby-bypass>true</msci:pstn-lobby-bypass>"
				"</ci:conference-description>"
				"<ci:conference-state>"
					"<ci:locked>false</ci:locked>"
				"</ci:conference-state>"
				"<msci:conference-view>%s</msci:conference-view>"
			"</ci:conference-info>"
		"</addConference>";

	gchar *conference_view = sfb_conf_new_view(sipe_private);

	conference_id = sfb_conf_new_id();
	trans = cccp_request(sipe_private, "SERVICE", sipe_private->focus_factory_uri,
			     NULL, process_conf_add_response,
			     CCCP_ADD_CONFERENCE,
			     conference_id, conference_view);
	g_free(conference_id);
	g_free(conference_view);

	if (trans) {
		struct transaction_payload *payload = g_new0(struct transaction_payload, 1);

		struct sfb_conf_add *add = g_new0(struct sfb_conf_add, 1);

		add->who = g_strdup(who);
		add->audio = audio;
		add->replaces = g_strdup(replaces);
		payload->destroy = sfb_conf_add_free;
		payload->data = add;
		trans->payload = payload;
	}
}

static void
accept_incoming_invite_conf(struct sipe_core_private *sipe_private,
			    gchar *focus_uri,
			    gboolean audio,
			    struct sipmsg *msg)
{
	struct sip_session *session;

	/* acknowledge invite */
	sipmsg_update_to_header_tag(msg);
	sip_transport_response(sipe_private, msg, 200, "OK", NULL);

	/* add self to conf */
	session = sipe_conf_create(sipe_private, NULL, focus_uri);
	session->is_call = audio;
#ifdef HAVE_VV
	if (audio) {
		/* SfbMac: they are adding somebody to the call with us */
		gchar *from = sipmsg_parse_from_address(msg);
		session->sfb_follows = sfb_media_direct_call_with(sipe_private, from);
		g_free(from);
	}
#endif
}

struct conf_accept_ctx {
	gchar *focus_uri;
	struct sipmsg *msg;
	struct sipe_user_ask_ctx *ask_ctx;

	SipeUserAskCb accept_cb;
	SipeUserAskCb decline_cb;

	gpointer user_data;
};

static void
conf_accept_ctx_free(struct conf_accept_ctx *ctx)
{
	g_return_if_fail(ctx != NULL);

	sipmsg_free(ctx->msg);
	g_free(ctx->focus_uri);
	g_free(ctx);
}

static void
conf_accept_cb(struct sipe_core_private *sipe_private, struct conf_accept_ctx *ctx)
{
	accept_incoming_invite_conf(sipe_private, ctx->focus_uri, TRUE, ctx->msg);
}

static void
conf_decline_cb(struct sipe_core_private *sipe_private, struct conf_accept_ctx *ctx)
{
	sip_transport_response(sipe_private,
			       ctx->msg,
			       603, "Decline", NULL);
}

void
sipe_conf_cancel_unaccepted(struct sipe_core_private *sipe_private,
			    struct sipmsg *msg)
{
	const gchar *callid1 = msg ? sipmsg_find_call_id_header(msg) : NULL;
	GSList *it = sipe_private->sessions_to_accept;
	while (it) {
		struct conf_accept_ctx *ctx = it->data;
		const gchar *callid2 = NULL;

		if (msg && ctx->msg)
			callid2 = sipmsg_find_call_id_header(ctx->msg);

		if (sipe_strequal(callid1, callid2)) {
			GSList *tmp;

			if (ctx->msg)
				sip_transport_response(sipe_private, ctx->msg,
						       487, "Request Terminated", NULL);

			if (msg)
				sip_transport_response(sipe_private, msg, 200, "OK", NULL);

			sipe_user_close_ask(ctx->ask_ctx);
			conf_accept_ctx_free(ctx);

			tmp = it;
			it = it->next;

			sipe_private->sessions_to_accept =
				g_slist_delete_link(sipe_private->sessions_to_accept, tmp);

			if (callid1)
				break;
		} else
			it = it->next;
	}
}

static void
accept_invitation_cb(struct sipe_core_private *sipe_private, gpointer data)
{
	struct conf_accept_ctx *ctx = data;

	sipe_private->sessions_to_accept =
			g_slist_remove(sipe_private->sessions_to_accept, ctx);

	if (ctx->accept_cb) {
		ctx->accept_cb(sipe_private, ctx);
	}

	conf_accept_ctx_free(ctx);
}

static void
decline_invitation_cb(struct sipe_core_private *sipe_private, gpointer data)
{
	struct conf_accept_ctx *ctx = data;

	sipe_private->sessions_to_accept =
			g_slist_remove(sipe_private->sessions_to_accept, ctx);

	if (ctx->decline_cb) {
		ctx->decline_cb(sipe_private, ctx);
	}

	conf_accept_ctx_free(ctx);
}

static void
ask_accept_invitation(struct sipe_core_private *sipe_private,
		      const gchar *focus_uri,
		      const gchar *question,
		      struct sipmsg *msg,
		      SipeUserAskCb accept_cb,
		      SipeUserAskCb decline_cb,
		      gpointer user_data)
{
	gchar **parts;
	gchar *alias;
	gchar *question_str;
	struct conf_accept_ctx *ctx;

	parts = g_strsplit(focus_uri, ";", 2);
	alias = sipe_buddy_get_alias(sipe_private, parts[0]);

	question_str = g_strdup_printf("%s %s", alias ? alias : parts[0], question);

	g_free(alias);
	g_strfreev(parts);

	ctx = g_new0(struct conf_accept_ctx, 1);
	sipe_private->sessions_to_accept =
			g_slist_append(sipe_private->sessions_to_accept, ctx);

	ctx->focus_uri = g_strdup(focus_uri);
	ctx->msg = msg ? sipmsg_copy(msg) : NULL;
	ctx->accept_cb = accept_cb;
	ctx->decline_cb = decline_cb;
	ctx->user_data = user_data;
	ctx->ask_ctx = sipe_user_ask(sipe_private, question_str,
				     _("Accept"), accept_invitation_cb,
				     _("Decline"), decline_invitation_cb,
				     ctx);

	g_free(question_str);
}

static void
ask_accept_voice_conference(struct sipe_core_private *sipe_private,
			    const gchar *focus_uri,
			    struct sipmsg *msg,
			    SipeUserAskCb accept_cb,
			    SipeUserAskCb decline_cb)
{
	gchar *question;
	const gchar *novv_note;

#ifdef HAVE_VV
	novv_note = "";
#else
	novv_note = _("\n\nAs this client was not compiled with voice call "
		      "support, if you accept, you will be able to contact "
		      "the other participants only via IM session.");
#endif

	question = g_strdup_printf(_("wants to invite you "
				     "to a conference call%s"), novv_note);

	ask_accept_invitation(sipe_private, focus_uri, question, msg,
			      accept_cb, decline_cb, NULL);

	g_free(question);
}

void
process_incoming_invite_conf(struct sipe_core_private *sipe_private,
			     struct sipmsg *msg)
{
	sipe_xml *xn_conferencing = sipe_xml_parse(msg->body, msg->bodylen);
	const sipe_xml *xn_focus_uri = sipe_xml_child(xn_conferencing, "focus-uri");
	const sipe_xml *xn_audio = sipe_xml_child(xn_conferencing, "audio");
	gchar *focus_uri = sipe_xml_data(xn_focus_uri);
	gboolean audio = sipe_strequal(sipe_xml_attribute(xn_audio, "available"), "true");

	sipe_xml_free(xn_conferencing);

	SIPE_DEBUG_INFO("We have received invitation to Conference. Focus URI=%s", focus_uri);

	if (audio) {
		sip_transport_response(sipe_private, msg, 180, "Ringing", NULL);
		ask_accept_voice_conference(sipe_private, focus_uri, msg,
					    (SipeUserAskCb) conf_accept_cb,
					    (SipeUserAskCb) conf_decline_cb);

	} else {
		accept_incoming_invite_conf(sipe_private, focus_uri, FALSE, msg);
	}

	g_free(focus_uri);
}

#ifdef HAVE_VV

/* SfbMac: "block" (with white space around it) or nothing; told: there is a filter */
static gboolean
sfb_media_is_blocked(const sipe_xml *media, gboolean *told)
{
	gchar *filter = sipe_xml_data(sipe_xml_child(media, "media-ingress-filter"));
	gboolean blocked = filter && sipe_strequal(g_strstrip(filter), "block");
	if (told) *told = filter != NULL;
	g_free(filter);
	return blocked;
}

/* SfbMac: the device of an address, "epid:..." up to the next parameter, or NULL */
static gchar *
sfb_device_of(const gchar *uri)
{
	const gchar *epid = uri ? strstr(uri, "epid:") : NULL;
	return epid ? g_strndup(epid, strcspn(epid, ";>")) : NULL;
}

/* SfbMac: ourselves in the roster: what the server knows of our microphone. The
 * user may be there with another device too: that one is not ours to change. */
static void
sfb_mic_of_roster(struct sipe_core_private *sipe_private,
		  struct sip_session *session,
		  const sipe_xml *user)
{
	struct sipe_media_call *call = sfb_media_conference_call(sipe_private, session);
	const sipe_xml *endpoint, *media, *ours = NULL, *audio = NULL;
	const gchar *entity;
	gchar *device;
	gboolean blocked, told, changed;
	guint found = 0, id;

	if (!call) return;
	device = sfb_device_of(sipe_private->contact);
	for (endpoint = sipe_xml_child(user, "endpoint"); endpoint; endpoint = sipe_xml_twin(endpoint)) {
		gchar *status, *other;
		gboolean connected;

		if (!sipe_strequal(sipe_xml_attribute(endpoint, "session-type"), "audio-video"))
			continue;
		status = sipe_xml_data(sipe_xml_child(endpoint, "status"));
		connected = sipe_strequal(status, "connected");
		g_free(status);
		if (!connected) continue;
		other = sfb_device_of(sipe_xml_attribute(endpoint, "endpoint-uri"));
		if (!device || !other) {
			ours = endpoint;
			found++;
		} else if (!g_ascii_strcasecmp(device, other)) {
			ours = endpoint;
			found = 1;
			g_free(other);
			break;
		}
		g_free(other);
	}
	g_free(device);
	if (found != 1) return;

	for (media = sipe_xml_child(ours, "media"); media && !audio; media = sipe_xml_twin(media)) {
		gchar *type = sipe_xml_data(sipe_xml_child(media, "type"));
		if (sipe_strequal(type, "audio")) audio = media;
		g_free(type);
	}
	entity = sipe_xml_attribute(ours, "entity");
	id = audio ? sipe_xml_int_attribute(audio, "id", 0) : 0;
	if (!entity || !id) return;

	if (!sipe_strequal(session->audio_video_entity, entity)) {
		sfb_conf_mic_reset(sipe_private, session);
		g_free(session->audio_video_entity);
		session->audio_video_entity = g_strdup(entity);
	}
	session->audio_media_id = id;

	blocked = sfb_media_is_blocked(audio, &told);
	if (!told && session->sfb_mic_known) return;
	changed = !session->sfb_mic_known || blocked != session->sfb_mic_blocked;
	session->sfb_mic_known = TRUE;
	session->sfb_mic_told = session->sfb_mic_told || told;
	session->sfb_mic_blocked = blocked;

	if (session->sfb_mic_pending) {
		if (blocked == session->sfb_mic_sent) sfb_mic_settled(sipe_private, session, FALSE);
	} else if (changed && blocked && !sfb_backend_media_muted(call)) {
		SIPE_DEBUG_INFO_NOFORMAT("sfb_mic_of_roster: our microphone was turned off in the meeting");
		sfb_backend_media_mute(call, FALSE);
	} else if (changed) {
		/* turned off before we were there, or turned on by somebody else: it stays off */
		sfb_conf_mic_changed(sipe_private, session);
	}
}

static void
call_accept_cb(struct sipe_core_private *sipe_private, struct conf_accept_ctx *ctx)
{
	struct sip_session *session;
	session = sipe_session_find_conference(sipe_private, ctx->focus_uri);

	if (session) {
		sipe_core_media_connect_conference(SIPE_CORE_PUBLIC,
						   session->chat_session);
	}
}

#ifdef HAVE_APPSHARE
sipe_appshare_role
sipe_core_conf_get_appshare_role(struct sipe_core_public *sipe_public,
				 struct sipe_chat_session *chat_session)
{
	if (chat_session) {
		gchar *mcu_uri;
		struct sipe_media_call *call;

		mcu_uri = sipe_conf_build_uri(chat_session->id, "applicationsharing");

		call = sipe_media_call_find(SIPE_CORE_PRIVATE, mcu_uri);

		g_free(mcu_uri);

		if (call) {
			return sipe_appshare_get_role(call);
		}
	}

	return SIPE_APPSHARE_ROLE_NONE;
}

static gboolean
process_conference_appshare_endpoint(const sipe_xml *endpoint)
{
	gboolean presentation_added = FALSE;
	const sipe_xml *media;

	for (media = sipe_xml_child(endpoint, "media");
	     media && !presentation_added;
	     media = sipe_xml_twin(media)) {
		gchar *type;
		gchar *media_state;
		gchar *status;

		type = sipe_xml_data(sipe_xml_child(media, "type"));
		media_state = sipe_xml_data(sipe_xml_child(media, "media-state"));
		status = sipe_xml_data(sipe_xml_child(media, "status"));

		if (sipe_strequal(type, "applicationsharing") &&
		    sipe_strequal(media_state, "connected") &&
		    sipe_strequal(status, "sendonly")) {
			presentation_added = TRUE;
		}

		g_free(type);
		g_free(media_state);
		g_free(status);
	}

	return(presentation_added);
}
#endif // HAVE_APPSHARE
#endif // HAVE_VV

#if defined(HAVE_VV) && defined(SFB_APPSHARE_VBSS)
/* SfbMac: who shows a screen in the meeting ([MS-CONFAS] 2.2.1.1.1) */
void sfb_conf_presenting(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenting);
void sfb_conf_presenters_told(struct sipe_backend_chat_session *bs);

static void
sfb_conf_screen_of_user(struct sipe_backend_chat_session *bs,
			const sipe_xml *user, const gchar *self)
{
	const gchar *uri = sipe_xml_attribute(user, "entity");
	const gchar *state = sipe_xml_attribute(user, "state");
	const sipe_xml *endpoint, *media;
	gboolean told = !sipe_strequal(state, "partial"), presenting = FALSE;

	if (!uri || !g_ascii_strcasecmp(uri, self)) return;
	for (endpoint = sipe_strequal(state, "deleted") ? NULL : sipe_xml_child(user, "endpoint");
	     endpoint;
	     endpoint = sipe_xml_twin(endpoint)) {
		gchar *connected;

		if (!sipe_strequal(sipe_xml_attribute(endpoint, "session-type"), "applicationsharing"))
			continue;
		told = TRUE;
		connected = sipe_xml_data(sipe_xml_child(endpoint, "status"));
		for (media = sipe_strequal(connected, "connected") ? sipe_xml_child(endpoint, "media") : NULL;
		     media;
		     media = sipe_xml_twin(media)) {
			gchar *type = sipe_xml_data(sipe_xml_child(media, "type"));
			gchar *status = sipe_xml_data(sipe_xml_child(media, "status"));
			gchar *media_state = sipe_xml_data(sipe_xml_child(media, "media-state"));
			if (sipe_strequal(type, "applicationsharing") &&
			    sipe_strequal(status, "sendonly") &&
			    !sipe_strequal(media_state, "joining"))
				presenting = TRUE;
			g_free(type);
			g_free(status);
			g_free(media_state);
		}
		g_free(connected);
	}
	if (told) sfb_conf_presenting(bs, uri, presenting);
}
#endif

/* SfbMac: the web address of the meeting, to invite others by */
void sfb_conf_link(struct sipe_backend_chat_session *bs, const gchar *link);

/* SfbMac: everybody in the meeting; the chat's list has only those with the chat.
 * The ids are the media sources ([MS-RTP]: the CSRCs of what the server sends), 0 = none. */
void sfb_conf_attendee(struct sipe_backend_chat_session *bs, const gchar *who, const gchar *name,
		       gboolean present, gboolean audio, gboolean camera, gboolean muted,
		       guint32 audio_id, guint32 video_id);

/* speaks: a microphone that is not turned off. The filter comes first, the status
 * follows when the call is negotiated again ([MS-CONFAV] 4.3). */
static void
sfb_conf_media_of_endpoint(const sipe_xml *endpoint, gboolean *camera, gboolean *speaks,
			   guint32 *audio_id, guint32 *video_id)
{
	const sipe_xml *media;

	for (media = sipe_xml_child(endpoint, "media"); media; media = sipe_xml_twin(media)) {
		gchar *type = sipe_xml_data(sipe_xml_child(media, "type"));
		gchar *status = sipe_xml_data(sipe_xml_child(media, "status"));
		gchar *source = sipe_xml_data(sipe_xml_child(media, "media-source-id"));
		guint32 id = source ? (guint32) g_ascii_strtoull(source, NULL, 10) : 0;

		if (sipe_strequal(type, "audio")) {
			*audio_id = id;
#ifdef HAVE_VV
			if (!sfb_media_is_blocked(media, NULL) && !sipe_strequal(status, "recvonly"))
				*speaks = TRUE;
#else
			*speaks = TRUE;
#endif
		} else if (sipe_strequal(type, "video")) {
			*video_id = id;
			*camera = sipe_strequal(status, "sendrecv") || sipe_strequal(status, "sendonly");
		}
		g_free(type);
		g_free(status);
		g_free(source);
	}
}

static void
sfb_conf_attendee_of_user(struct sipe_backend_chat_session *bs, const sipe_xml *user)
{
	const gchar *uri = sipe_xml_attribute(user, "entity");
	const gchar *state = sipe_xml_attribute(user, "state");
	const sipe_xml *endpoint;
	gboolean present = FALSE, audio = FALSE, audio_told = FALSE, camera = FALSE, speaks = FALSE;
	guint32 audio_id = 0, video_id = 0;
	gchar *name;

	if (!uri) return;
	for (endpoint = sipe_strequal(state, "deleted") ? NULL : sipe_xml_child(user, "endpoint");
	     endpoint;
	     endpoint = sipe_xml_twin(endpoint)) {
		gchar *status = sipe_xml_data(sipe_xml_child(endpoint, "status"));
		gboolean connected = sipe_strequal(status, "connected") &&
			!sipe_strequal(sipe_xml_attribute(endpoint, "state"), "deleted");
		g_free(status);

		if (sipe_strequal(sipe_xml_attribute(endpoint, "session-type"), "audio-video")) {
			audio_told = TRUE;
			audio = audio || connected;
			if (connected) sfb_conf_media_of_endpoint(endpoint, &camera, &speaks, &audio_id, &video_id);
		}
		present = present || connected;
	}
	/* a part of the user without the audio changes nothing we show */
	if (sipe_strequal(state, "partial") && !(audio_told && present)) return;

	name = sipe_xml_data(sipe_xml_child(user, "display-text"));
	sfb_conf_attendee(bs, uri, name, present, audio, camera,
			  audio_id && !speaks, audio_id, video_id);
	g_free(name);
}

/* SfbMac: told to the UI: a person's role, and whether the meeting is locked */
void sfb_conf_role_told(struct sipe_backend_chat_session *bs, const gchar *who, gboolean presenter);
void sfb_conf_lock_told(struct sipe_backend_chat_session *bs, gboolean locked);

/* SfbMac: the address and the microphones of a person, to manage them by */
static void
sfb_conf_people_of_user(struct sip_session *session, const sipe_xml *user)
{
	const gchar *uri = sipe_xml_attribute(user, "entity");
	const gchar *state = sipe_xml_attribute(user, "state");
	const sipe_xml *endpoint, *media;
	struct sfb_person *person;
	gchar *key;

	if (!uri) return;
	if (!session->sfb_people)
		session->sfb_people = g_hash_table_new_full(g_str_hash, g_str_equal,
							    g_free, sfb_person_free);
	key = g_ascii_strdown(uri, -1);
	if (sipe_strequal(state, "deleted")) {
		g_hash_table_remove(session->sfb_people, key);
		g_free(key);
		return;
	}
	person = g_hash_table_lookup(session->sfb_people, key);
	if (person) {
		g_free(key);
	} else {
		person = g_new0(struct sfb_person, 1);
		person->uri = g_strdup(uri);
		g_hash_table_insert(session->sfb_people, key, person);
	}
	/* only a part of the user leaves the devices it does not name as they were */
	if (!sipe_strequal(state, "partial")) {
		g_slist_free_full(person->mics, sfb_person_mic_free);
		person->mics = NULL;
	}
	for (endpoint = sipe_xml_child(user, "endpoint"); endpoint; endpoint = sipe_xml_twin(endpoint)) {
		const gchar *entity = sipe_xml_attribute(endpoint, "entity");
		struct sfb_person_mic *mic = NULL;
		gboolean connected;
		gchar *status;
		GSList *entry;

		if (!entity ||
		    !sipe_strequal(sipe_xml_attribute(endpoint, "session-type"), "audio-video"))
			continue;
		for (entry = person->mics; entry && !mic; entry = entry->next)
			if (sipe_strequal(((struct sfb_person_mic *) entry->data)->entity, entity))
				mic = entry->data;
		status = sipe_xml_data(sipe_xml_child(endpoint, "status"));
		connected = sipe_strequal(status, "connected") &&
			!sipe_strequal(sipe_xml_attribute(endpoint, "state"), "deleted");
		g_free(status);
		if (!connected) {
			if (mic) {
				person->mics = g_slist_remove(person->mics, mic);
				sfb_person_mic_free(mic);
			}
			continue;
		}
		for (media = sipe_xml_child(endpoint, "media"); media; media = sipe_xml_twin(media)) {
			gchar *type = sipe_xml_data(sipe_xml_child(media, "type"));
			guint id = sipe_xml_int_attribute(media, "id", 0);
			if (sipe_strequal(type, "audio") && id) {
				if (!mic) {
					mic = g_new0(struct sfb_person_mic, 1);
					mic->entity = g_strdup(entity);
					person->mics = g_slist_append(person->mics, mic);
				}
				mic->id = id;
#ifdef HAVE_VV
				mic->blocked = sfb_media_is_blocked(media, NULL);
#endif
			}
			g_free(type);
		}
	}
}

void
sipe_process_conference(struct sipe_core_private *sipe_private,
			struct sipmsg *msg)
{
	sipe_xml *xn_conference_info;
	const sipe_xml *node;
	const sipe_xml *xn_subject;
	const gchar *focus_uri;
	struct sip_session *session;
	gboolean just_joined = FALSE;
#ifdef HAVE_VV
	gboolean audio_was_added = FALSE;
#ifdef HAVE_APPSHARE
	gboolean presentation_was_added = FALSE;
#endif
#endif // HAVE_VV

	if (msg->response != 0 && msg->response != 200) return;

	if (msg->bodylen == 0 || msg->body == NULL || !sipe_strequal(sipmsg_find_event_header(msg), "conference")) return;

	xn_conference_info = sipe_xml_parse(msg->body, msg->bodylen);
	if (!xn_conference_info) return;

	focus_uri = sipe_xml_attribute(xn_conference_info, "entity");
	session = sipe_session_find_conference(sipe_private, focus_uri);

	if (!session) {
		SIPE_DEBUG_INFO("sipe_process_conference: unable to find conf session with focus=%s", focus_uri);
		return;
	}

	if (session->sfb_plan) {
		gchar *link = sipe_xml_data(sipe_xml_child(xn_conference_info, "conference-description/join-url"));
		sfb_conf_plan_done(sipe_private, session, link, NULL);
		g_free(link);
		sipe_xml_free(xn_conference_info);
		return;
	}

	if (!session->chat_session->backend) {
		gchar *self = sip_uri_self(sipe_private);

		/* create chat */
		session->chat_session->backend = sipe_backend_chat_create(SIPE_CORE_PUBLIC,
									  session->chat_session,
									  session->chat_session->title,
									  self);
		just_joined = TRUE;
		/* @TODO ask for full state (re-subscribe) if it was a partial one -
		 * this is to obtain full list of conference participants.
		 */
		 g_free(self);
	}

	/* subject */
	if ((xn_subject = sipe_xml_child(xn_conference_info, "conference-description/subject"))) {
		g_free(session->subject);
		session->subject = sipe_xml_data(xn_subject);
		sipe_backend_chat_topic(session->chat_session->backend, session->subject);
		SIPE_DEBUG_INFO("sipe_process_conference: subject=%s", session->subject ? session->subject : "");
	}

	/* IM MCU URI */
	if (!session->im_mcu_uri) {
		for (node = sipe_xml_child(xn_conference_info, "conference-description/conf-uris/entry");
		     node;
		     node = sipe_xml_twin(node))
		{
			gchar *purpose = sipe_xml_data(sipe_xml_child(node, "purpose"));

			if (sipe_strequal("chat", purpose)) {
				g_free(purpose);
				session->im_mcu_uri = sipe_xml_data(sipe_xml_child(node, "uri"));
				SIPE_DEBUG_INFO("sipe_process_conference: im_mcu_uri=%s", session->im_mcu_uri);
				break;
			}
			g_free(purpose);
		}
	}

	/* organizer */
	if (!session->chat_session->organizer) {
		node = sipe_xml_child(xn_conference_info, "conference-description/organizer/display-name");
		if (node) {
			session->chat_session->organizer = sipe_xml_data(node);
		}
	}

	/* join URL */
	if (!session->chat_session->join_url) {
		node = sipe_xml_child(xn_conference_info, "conference-description/join-url");
		if (node) {
			session->chat_session->join_url = sipe_xml_data(node);
			sfb_conf_link(session->chat_session->backend, session->chat_session->join_url);
		}
	}

	/* dial-in conference id */
	if (!session->chat_session->dial_in_conf_id) {
		node = sipe_xml_child(xn_conference_info, "conference-description/pstn-access/id");
		if (node) {
			session->chat_session->dial_in_conf_id = sipe_xml_data(node);
		}
	}

#if defined(HAVE_VV) && defined(SFB_APPSHARE_VBSS)
	if (sipe_strequal(sipe_xml_attribute(xn_conference_info, "state"), "full"))
		sfb_conf_presenting(session->chat_session->backend, NULL, FALSE);
#endif
	if (sipe_strequal(sipe_xml_attribute(xn_conference_info, "state"), "full"))
	{
		sfb_conf_attendee(session->chat_session->backend, NULL, NULL,
				  FALSE, FALSE, FALSE, FALSE, 0, 0);
		if (session->sfb_people) g_hash_table_remove_all(session->sfb_people);
	}
	/* users */
	for (node = sipe_xml_child(xn_conference_info, "users/user"); node; node = sipe_xml_twin(node)) {
		const gchar *user_uri = sipe_xml_attribute(node, "entity");
		const gchar *state = sipe_xml_attribute(node, "state");
		gchar *role = sipe_xml_data(sipe_xml_child(node, "roles/entry"));
		gboolean is_operator = sipe_strequal(role, "presenter");
		gboolean is_in_im_mcu = FALSE;
		gchar *self = sip_uri_self(sipe_private);

#if defined(HAVE_VV) && defined(SFB_APPSHARE_VBSS)
		sfb_conf_screen_of_user(session->chat_session->backend, node, self);
#endif
		sfb_conf_attendee_of_user(session->chat_session->backend, node);
		sfb_conf_people_of_user(session, node);
		if (role && user_uri && !sipe_strequal(state, "deleted"))
			sfb_conf_role_told(session->chat_session->backend, user_uri, is_operator);
		if (sipe_strequal("deleted", state)) {
			if (sipe_backend_chat_find(session->chat_session->backend, user_uri)) {
				sipe_backend_chat_remove(session->chat_session->backend,
							 user_uri);
			}
		} else {
			/* endpoints */
			const sipe_xml *endpoint;
			for (endpoint = sipe_xml_child(node, "endpoint"); endpoint; endpoint = sipe_xml_twin(endpoint)) {
				const gchar *session_type;
				gchar *status = sipe_xml_data(sipe_xml_child(endpoint, "status"));
				gboolean connected = sipe_strequal("connected", status);
				g_free(status);

				if (!connected)
					continue;

				session_type = sipe_xml_attribute(endpoint, "session-type");

				if (sipe_strequal("chat", session_type)) {
					is_in_im_mcu = TRUE;
					if (!sipe_backend_chat_find(session->chat_session->backend, user_uri)) {
						sipe_backend_chat_add(session->chat_session->backend,
								      user_uri,
								      !just_joined && g_ascii_strcasecmp(user_uri, self));
					}
					if (is_operator) {
						sipe_backend_chat_operator(session->chat_session->backend,
									   user_uri);
					}
				} else if (sipe_strequal("audio-video", session_type)) {
#ifdef HAVE_VV
					if (!session->is_call)
						audio_was_added = TRUE;
#endif
				} else if (sipe_strequal("applicationsharing", session_type)) {
#ifdef HAVE_APPSHARE
					if (sipe_core_conf_get_appshare_role(SIPE_CORE_PUBLIC,
									     session->chat_session) == SIPE_APPSHARE_ROLE_NONE &&
					    !sipe_strequal(user_uri, self)) {
						presentation_was_added = process_conference_appshare_endpoint(endpoint);
					}
#endif
				}
			}
#ifdef HAVE_VV
			if (user_uri && !g_ascii_strcasecmp(user_uri, self))
				sfb_mic_of_roster(sipe_private, session, node);
#endif
			if (!is_in_im_mcu) {
				if (sipe_backend_chat_find(session->chat_session->backend, user_uri)) {
					sipe_backend_chat_remove(session->chat_session->backend,
								 user_uri);
				}
			}
		}
		g_free(role);
		g_free(self);
	}

#if defined(HAVE_VV) && defined(SFB_APPSHARE_VBSS)
	sfb_conf_presenters_told(session->chat_session->backend);
#endif
#ifdef HAVE_VV
	if (audio_was_added) {
		session->is_call = TRUE;
		ask_accept_voice_conference(sipe_private, focus_uri, NULL,
					    (SipeUserAskCb) call_accept_cb,
					    NULL);
	}
#ifdef HAVE_APPSHARE
	if (presentation_was_added) {
		sipe_core_appshare_connect_conference(SIPE_CORE_PUBLIC,
						      session->chat_session,
						      TRUE);
	}
#endif
#endif // HAVE_VV

	/* entity-view, locked */
	for (node = sipe_xml_child(xn_conference_info, "conference-view/entity-view");
	     node;
	     node = sipe_xml_twin(node)) {

		const sipe_xml *xn_type = sipe_xml_child(node, "entity-state/media/entry/type");
		gchar *tmp = NULL;
		/* SfbMac: the lock is of the focus; its view has no media */
		if (sipe_strcase_equal(sipe_xml_attribute(node, "entity"), focus_uri)) {
			gchar *locked = sipe_xml_data(sipe_xml_child(node, "entity-state/locked"));
			if (locked) {
				session->sfb_focus_locks = TRUE;
				sfb_conf_lock_told(session->chat_session->backend, sipe_strequal(locked, "true"));
			}
			g_free(locked);
			continue;
		}
		if (xn_type && sipe_strequal("chat", (tmp = sipe_xml_data(xn_type)))) {
			const sipe_xml *xn_locked = sipe_xml_child(node, "entity-state/locked");
			if (xn_locked) {
				gchar *locked = sipe_xml_data(xn_locked);
				gboolean prev_locked = session->locked;
				session->locked = sipe_strequal(locked, "true");
				if (prev_locked && !session->locked) {
					sipe_user_present_info(sipe_private, session,
							       _("This conference is no longer locked. Additional participants can now join."));
				}
				if (!prev_locked && session->locked) {
					sipe_user_present_info(sipe_private, session,
							       _("This conference is locked. Nobody else can join the conference while it is locked."));
				}

				SIPE_DEBUG_INFO("sipe_process_conference: session->locked=%s",
						session->locked ? "TRUE" : "FALSE");
				if (!session->sfb_focus_locks)
					sfb_conf_lock_told(session->chat_session->backend, session->locked);
				g_free(locked);
			}
		}
		g_free(tmp);
	}
	sipe_xml_free(xn_conference_info);

	if (session->im_mcu_uri) {
		struct sip_dialog *dialog = sipe_dialog_find(session, session->im_mcu_uri);
		if (!dialog) {
			dialog = sipe_dialog_add(session);

			dialog->callid = g_strdup(session->callid);
			dialog->with = g_strdup(session->im_mcu_uri);

			/* send INVITE to IM MCU */
			sipe_im_invite(sipe_private, session, dialog->with, NULL, NULL, NULL, FALSE);
		}
	}

	sipe_process_pending_invite_queue(sipe_private, session);
}

void
sipe_conf_immcu_closed(struct sipe_core_private *sipe_private,
		       struct sip_session *session)
{
	sipe_user_present_info(sipe_private, session,
			       _("You have been disconnected from this conference."));
	sipe_backend_chat_close(session->chat_session->backend);
}

void
conf_session_close(struct sipe_core_private *sipe_private,
		   struct sip_session *session)
{
	if (session) {
		/* unsubscribe from focus */
		sipe_subscribe_conference(sipe_private,
					  session->chat_session->id, TRUE);

		if (session->focus_dialog) {
			/* send BYE to focus */
			sip_transport_bye(sipe_private, session->focus_dialog);
		}
	}
}

void
sipe_process_imdn(struct sipe_core_private *sipe_private,
		  struct sipmsg *msg)
{
	gchar *with = sipmsg_parse_from_address(msg);
	const gchar *callid = sipmsg_find_call_id_header(msg);
	static struct sip_session *session;
	sipe_xml *xn_imdn;
	const sipe_xml *node;
	gchar *message_id;

	session = sipe_session_find_chat_or_im(sipe_private, callid, with);
	if (!session) {
		SIPE_DEBUG_INFO("sipe_process_imdn: unable to find conf session with callid=%s", callid);
		g_free(with);
		return;
	}

	xn_imdn = sipe_xml_parse(msg->body, msg->bodylen);
	message_id = sipe_xml_data(sipe_xml_child(xn_imdn, "message-id"));

	/* recipient */
	for (node = sipe_xml_child(xn_imdn, "recipient"); node; node = sipe_xml_twin(node)) {
		gchar *tmp = parse_from(sipe_xml_attribute(node, "uri"));
		gchar *uri = parse_from(tmp);
		gchar *status = sipe_xml_data(sipe_xml_child(node, "status"));
		guint error = status ? g_ascii_strtoull(status, NULL, 10) : 0;
		/* default to error if missing or conversion failed */
		if ((error == 0) || (error >= 300))
			sipe_user_present_message_undelivered(sipe_private,
							      session,
							      error,
							      -1,
							      uri,
							      0);
		g_free(status);
		g_free(tmp);
		g_free(uri);
	}

	sipe_xml_free(xn_imdn);

	g_hash_table_remove(session->conf_unconfirmed_messages, message_id);
	SIPE_DEBUG_INFO("sipe_process_imdn: removed message %s from conf_unconfirmed_messages(count=%d)",
			message_id, g_hash_table_size(session->conf_unconfirmed_messages));
	g_free(message_id);
	g_free(with);
}

void sipe_core_conf_make_leader(struct sipe_core_public *sipe_public,
				gpointer parameter,
				const gchar *buddy_name)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sipe_chat_session *chat_session = parameter;
	struct sip_session *session;

	SIPE_DEBUG_INFO("sipe_core_conf_make_leader: chat_title=%s",
			chat_session->title);

	session = sipe_session_find_chat(sipe_private, chat_session);
	sipe_conf_modify_user_role(sipe_private, session, buddy_name);
}

void sipe_core_conf_remove_from(struct sipe_core_public *sipe_public,
				gpointer parameter,
				const gchar *buddy_name)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sipe_chat_session *chat_session = parameter;
	struct sip_session *session;

	SIPE_DEBUG_INFO("sipe_core_conf_remove_from: chat_title=%s",
			chat_session->title);

	session = sipe_session_find_chat(sipe_private, chat_session);
	sipe_conf_delete_user(sipe_private, session, buddy_name);
}

gchar *
sipe_conf_build_uri(const gchar *focus_uri, const gchar *session_type)
{
	gchar **parts = g_strsplit(focus_uri, ":focus:", 2);
	gchar *result = NULL;

	if (g_strv_length(parts) == 2) {
		result = g_strconcat(parts[0], ":", session_type, ":", parts[1],
				     NULL);
	}

	g_strfreev(parts);
	return result;
}

static gchar *
access_numbers_info(struct sipe_core_public *sipe_public)
{
	GString *result = g_string_new("");
	GList *keys = g_hash_table_get_keys(SIPE_CORE_PRIVATE->access_numbers);
	keys = g_list_sort(keys, (GCompareFunc)g_strcmp0);

	for (; keys; keys = g_list_delete_link(keys, keys)) {
		gchar *value;
		value = g_hash_table_lookup(SIPE_CORE_PRIVATE->access_numbers,
					    keys->data);

		g_string_append(result, keys->data);
		g_string_append(result, "&nbsp;&nbsp;&nbsp;&nbsp;");
		g_string_append(result, value);
		g_string_append(result, "<br/>");
	}

	return g_string_free(result, FALSE);
}

gchar *
sipe_core_conf_entry_info(struct sipe_core_public *sipe_public,
			  struct sipe_chat_session *chat_session)
{
	gchar *access_info = access_numbers_info(sipe_public);
	gchar *result = g_strdup_printf(
			"<b><font size=\"+1\">%s</font></b><br/>"
			"<b>%s:</b> %s<br/>"
			"<b>%s:</b> %s<br/>"
			"<br/>"
			"<b>%s:</b><br/>"
			"%s<br/>"
			"<br/>"
			"<b>%s:</b> %s<br/>"
			"<br/>"
			"<b><font size=\"+1\">%s</font></b><br/>"
			"%s",
			_("Dial-in info"),
			_("Number"),
			SIPE_CORE_PRIVATE->default_access_number ? SIPE_CORE_PRIVATE->default_access_number : "",
			_("Conference ID"),
			chat_session->dial_in_conf_id ? chat_session->dial_in_conf_id : "",
			_("Meeting link"),
			chat_session->join_url ? chat_session->join_url : "",
			_("Organizer"),
			chat_session->organizer ? chat_session->organizer : "",
			_("Alternative dial-in numbers"),
			access_info);

	g_free(access_info);

	return result;
}

/*
  Local Variables:
  mode: c
  c-file-style: "bsd"
  indent-tabs-mode: t
  tab-width: 8
  End:
*/
