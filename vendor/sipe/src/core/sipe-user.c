/**
 * @file sipe-user.c
 *
 * pidgin-sipe
 *
 * Copyright (C) 2010-2019 SIPE Project <http://sipe.sourceforge.net/>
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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <glib.h>

#include "sipe-common.h"
#include "sipmsg.h"
#include "sip-transport.h"
#include "sipe-backend.h"
#include "sipe-chat.h"
#include "sipe-core.h"
#include "sipe-core-private.h"
#include "sipe-dialog.h"
#include "sipe-im.h"
#include "sipe-nls.h"
#include "sipe-session.h"
#include "sipe-user.h"
#include "sipe-utils.h"

void sipe_user_present_info(struct sipe_core_private *sipe_private,
			    struct sip_session *session,
			    const gchar *message)
{
	sipe_backend_notify_message_info(SIPE_CORE_PUBLIC,
					 session->chat_session ? session->chat_session->backend : NULL,
					 session->with,
					 message);
}

void sipe_user_present_error(struct sipe_core_private *sipe_private,
			     struct sip_session *session,
			     const gchar *message)
{
	sipe_backend_notify_message_error(SIPE_CORE_PUBLIC,
					  session->chat_session ? session->chat_session->backend : NULL,
					  session->with,
					  message);
}

/* SfbMac patch: implemented by the backend, names the message by its number */
void sfb_im_undelivered(struct sipe_core_public *pub, const gchar *peer,
			const gchar *text, gint64 id);

void sipe_user_present_message_undelivered(struct sipe_core_private *sipe_private,
					   struct sip_session *session,
					   int sip_error,
					   int sip_warning,
					   const gchar *who,
					   gint64 id)
{
	/* SfbMac: one short line (translated by the GUI); the undelivered text itself is not
	 * repeated (it is still in the chat, right above). */
	const char *label;
	gchar *text;
	const gchar *address = session->with ? session->with : who;
	const gchar *domain = address ? strchr(address, '@') : NULL;
	gboolean elsewhere = domain && !sipe_strcase_equal(domain + 1, SIPE_CORE_PUBLIC->sip_domain);
	if (sip_error == 606 && sip_warning == 309) { /* Message contents not allowed by policy */
		label = "The message was not delivered: it contains a link or other content blocked by the administrator";
	} else if (sip_error == 403) {
		label = "The message for %s was not delivered: the server does not allow messages to this person";
	} else if (sip_error == 404) {
		label = "The message for %s was not delivered: the server does not know this person";
	} else if (elsewhere && (sip_error == 502 || sip_error == 503 || sip_error == 504)) {
		label = "The message for %s was not delivered: the server has no connection with the person's organization";
	} else if (sip_error == 500 || sip_error == 503 || sip_error == 504 || sip_error == 603) {
		label = "The message for %s was not delivered: the service is unavailable";
	} else if (sip_error == 486) { /* Busy Here */
		label = "The message for %s was not delivered: the person asked not to be disturbed";
	} else if (sip_error == 415) { /* Unsupported media type */
		label = "The message for %s was not delivered: their program does not support such messages";
	} else {
		label = "The message for %s was not delivered: the person is offline";
	}
	text = strstr(label, "%s") ? g_strdup_printf(label, who ? who : "") : g_strdup(label);
	if (session->chat_session)
		sipe_user_present_error(sipe_private, session, text);
	else
		sfb_im_undelivered(SIPE_CORE_PUBLIC, session->with, text, id);
	g_free(text);
}

static gboolean process_info_typing_response(struct sipe_core_private *sipe_private,
					     struct sipmsg *msg,
					     SIPE_UNUSED_PARAMETER struct transaction *trans)
{
	/* Indicates dangling IM session which needs to be dropped */
	if (msg->response == 408 || /* Request timeout */
	    msg->response == 480 || /* Temporarily Unavailable */
	    msg->response == 481) { /* Call/Transaction Does Not Exist */
		gchar *with = sipmsg_parse_to_address(msg);
		struct sip_session *session = sipe_session_find_im(sipe_private, with);
		struct sip_dialog *dialog = sipe_dialog_find(session, with);
		/* SfbMac patch: only the conversation the notice was sent in */
		if (sipe_dialog_is_answered(dialog, msg))
			sipe_im_cancel_dangling(sipe_private, session, dialog, with);
		g_free(with);
	}	
	return(TRUE);
}

/* SfbMac patch: BizLink sends its read receipts and reactions inside the keyboard
 * activity notice, with the real typing status: other clients read only <status>. */
static void send_keyboard_activity(struct sipe_core_public *sipe_public,
				   const gchar *to,
				   gboolean typing,
				   const gchar *extra)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sipe_session_find_im(sipe_private, to);
	struct sip_dialog *dialog = sipe_dialog_find(session, to);

	/* only enable this debug output while testing
	SIPE_DEBUG_INFO("sipe_core_user_feedback_typing session %p (%s) dialog %p (%s) established %s",
			session, session ? session->callid : "N/A",
			dialog, dialog ? dialog->callid : "N/A",
			(dialog && dialog->is_established) ? "YES" : "NO"); */

	if (session && dialog && dialog->is_established) {
		gchar *body = g_strdup_printf("<?xml version=\"1.0\"?>"
				       "<KeyboardActivity>"
				       " <status status=\"%s\" />"
				       "%s"
				       "</KeyboardActivity>",
				       typing ? "type" : "idle",
				       extra ? extra : "");
		sip_transport_info(sipe_private,
				   "Content-Type: application/xml\r\n",
				   body,
				   dialog,
				   process_info_typing_response);
		g_free(body);
	}
}

void sipe_core_user_feedback_typing(struct sipe_core_public *sipe_public,
				    const gchar *to,
				    gboolean typing)
{
	send_keyboard_activity(sipe_public, to, typing, NULL);
}

void sipe_core_user_read_receipt(struct sipe_core_public *sipe_public,
				 const gchar *to,
				 gboolean typing,
				 const gchar *last)
{
	gchar *read = g_markup_printf_escaped(" <bizlinkRead last=\"%s\" />", last ? last : "");
	send_keyboard_activity(sipe_public, to, typing, read);
	g_free(read);
}

/* SfbMac patch: a reaction to a message, or the confirmation of one received.
 * Without a conversation a reaction opens one, with no message in it; the
 * caller sends the reaction again until it is confirmed. */
void sipe_core_user_reaction(struct sipe_core_public *sipe_public,
			     const gchar *to,
			     gboolean typing,
			     const gchar *message,
			     const gchar *emoji,
			     gboolean confirm)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sipe_session_find_im(sipe_private, to);

	if (sipe_dialog_find(session, to)) {
		gchar *reaction = g_markup_printf_escaped(" <bizlinkReaction message=\"%s\" emoji=\"%s\" confirm=\"%d\" />",
							  message, emoji ? emoji : "", confirm ? 1 : 0);
		send_keyboard_activity(sipe_public, to, typing, reaction);
		g_free(reaction);
	} else if (!confirm) {
		session = sipe_session_find_or_add_im(sipe_private, to);
		sipe_im_invite(sipe_private, session, to, NULL, NULL, NULL, FALSE);
	}
}

/* SfbMac patch: a new text for a message of ours, or what became of the peer's request
 * (answer: 0 a request, 1 done, 2 not done). "text" is base64: an attribute keeps
 * no line breaks; empty = the message is deleted. Only goes out in a conversation that is
 * open: unlike a reaction it opens none, for nobody may answer the INVITE, and the messages
 * written meanwhile would wait for it and fail with it. */
void sipe_core_user_edit(struct sipe_core_public *sipe_public,
			 const gchar *to,
			 gboolean typing,
			 const gchar *message,
			 const gchar *text,
			 int revision,
			 int answer)
{
	struct sipe_core_private *sipe_private = SIPE_CORE_PRIVATE;
	struct sip_session *session = sipe_session_find_im(sipe_private, to);

	if (sipe_dialog_find(session, to)) {
		gchar *edit = g_markup_printf_escaped(" <bizlinkEdit message=\"%s\" text=\"%s\" revision=\"%d\" answer=\"%d\" />",
						      message, text ? text : "", revision, answer);
		send_keyboard_activity(sipe_public, to, typing, edit);
		g_free(edit);
	}
}

struct sipe_user_ask_ctx {
	struct sipe_core_private *sipe_private;
	gpointer accept_cb;
	gpointer decline_cb;
	gpointer data;
};

struct sipe_user_ask_ctx * sipe_user_ask(struct sipe_core_private *sipe_private,
					 const gchar *message,
					 const gchar *accept_label,
					 SipeUserAskCb accept_cb,
					 const gchar *decline_label,
					 SipeUserAskCb decline_cb,
					 gpointer data)
{
	struct sipe_user_ask_ctx *ctx = g_new0(struct sipe_user_ask_ctx, 1);
	ctx->sipe_private = sipe_private;
	ctx->accept_cb = accept_cb;
	ctx->decline_cb = decline_cb;
	ctx->data = data;

	sipe_backend_user_ask(SIPE_CORE_PUBLIC, message,
			      accept_label, decline_label,
			      ctx);

	return ctx;
}

void sipe_core_user_ask_cb(gpointer context, gboolean accepted)
{
	struct sipe_user_ask_ctx *ctx = context;

	if (accepted && ctx->accept_cb)
		((SipeUserAskCb)ctx->accept_cb)(ctx->sipe_private, ctx->data);
	else if (ctx->decline_cb)
		((SipeUserAskCb)ctx->decline_cb)(ctx->sipe_private, ctx->data);

	g_free(ctx);
}

struct sipe_user_ask_ctx * sipe_user_ask_choice(struct sipe_core_private *sipe_private,
						const gchar *message,
						GSList *choices,
						SipeUserAskChoiceCb callback,
						gpointer data)
{
	struct sipe_user_ask_ctx *ctx = g_new0(struct sipe_user_ask_ctx, 1);
	ctx->sipe_private = sipe_private;
	ctx->accept_cb = callback;
	ctx->decline_cb = NULL;
	ctx->data = data;

	sipe_backend_user_ask_choice(SIPE_CORE_PUBLIC, message, choices, ctx);

	return ctx;
}

void sipe_core_user_ask_choice_cb(gpointer context, guint choice_id)
{
	struct sipe_user_ask_ctx *ctx = context;

	if (ctx->accept_cb) {
		((SipeUserAskChoiceCb)ctx->accept_cb)(ctx->sipe_private,
						      ctx->data, choice_id);
	}

	g_free(ctx);
}

void sipe_user_close_ask(struct sipe_user_ask_ctx *context)
{
	sipe_backend_user_close_ask(context);
	g_free(context);
}

/*
  Local Variables:
  mode: c
  c-file-style: "bsd"
  indent-tabs-mode: t
  tab-width: 8
  End:
*/
