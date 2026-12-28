/* Internal state of the macOS SIPE backend. GPLv2+. */
#ifndef SFB_PRIVATE_H
#define SFB_PRIVATE_H

#include "config.h"

#ifndef SFB_PORTABLE
#include <dispatch/dispatch.h>
#elif defined(SFB_QT_MEDIA)
#include "media-queue.h"
#endif
#include <glib.h>
#include <time.h>

#include "sipe-common.h"
#include "sipe-backend.h"
#include "sipe-core.h"

#include "csipe.h"

/* sfb-kerberos.c: is there a ticket to sign in with; if not, *err says so (static string) */
gboolean sfb_kerberos_ready(const gchar **err);

struct sfb_buddy {
	gchar *uri;
	gchar *group;
	gchar *alias;        /* local alias */
	gchar *server_alias; /* display name from server */
	gchar *photo_hash;
	GHashTable *strings; /* sipe_buddy_info_fields (as pointer) -> gchar* */
	guint activity;
	time_t last_active;
};

struct sfb_chat {
	struct sipe_chat_session *session;
	gchar *title;
	gchar *nick;
	GHashTable *members;   /* uri -> GINT_TO_POINTER(is_operator) */
	/* the screen shown in the meeting, sfb-appshare.c */
	GSList *presenters;    /* who shows it now, by the roster */
	gchar *screen_for;     /* whose screen was offered to the user already */
	guint screen_tries;        /* calls made because the picture stayed paused */
	void *screen;          /* our viewer's call, if there is one */
};

struct sipe_backend_private {
	sfb_client *client;
};

struct sfb_client {
	struct sipe_core_public *public;
	struct sipe_backend_private backend;

	sfb_event_cb cb;
	void *cb_ctx;
	gboolean debug;

	/* connect parameters */
	guint transport;
	guint auth;
	gchar *server;
	gchar *port;
	gchar *user_agent;
	gboolean browser;        /* SFB_AUTH_BROWSER */
	GHashTable *tokens;      /* resource -> struct sfb_token */

	gboolean valid;          /* FALSE once disconnecting */
	gboolean connected;

	/* self status */
	guint activity;
	gchar *note;

	GList *buddies;          /* struct sfb_buddy* */
	GList *groups;           /* gchar* */
	GList *chats;            /* struct sfb_chat* */
	GList *transports;       /* struct sfb_transport* */
	GList *timers;           /* struct sfb_timer* */
	GList *dns_queries;      /* struct sipe_dns_query* */
	GList *calls;            /* struct sipe_media_call* (live calls) */
	GList *xfers;            /* struct sipe_backend_file_transfer* */
#if !defined(SFB_PORTABLE) || defined(SFB_QT_MEDIA)
	sfb_video_cb video_cb;   /* set once before connecting */
	void *video_ctx;
	sfb_input_cb input_cb;   /* the same */
	void *input_ctx;
#endif
	int64_t next_search_token;
};

/* How long a connection may take to open, TLS included. While the client looks for
 * the server itself, an address that keeps silent must leave time for the next ones
 * (the GUI waits for a minute then). */
#define SFB_CONNECT_TIMEOUT_SEC 20
#define SFB_SEARCH_TIMEOUT_SEC 7
static inline guint sfb_connect_timeout(const sfb_client *c)
{
	return c && !c->server && !c->connected ? SFB_SEARCH_TIMEOUT_SEC : SFB_CONNECT_TIMEOUT_SEC;
}

/* serial queue that runs the SIPE core and all backend callbacks */
#ifndef SFB_PORTABLE
dispatch_queue_t sfb_queue(void);
#elif defined(SFB_QT_MEDIA)
#define sfb_queue() ((dispatch_queue_t) NULL)
#endif

static inline sfb_client *sfb_client_of(struct sipe_core_public *sipe_public)
{
	return sipe_public && sipe_public->backend_private ?
		sipe_public->backend_private->client : NULL;
}

#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
void sfb_emit_cached_self_photo(sfb_client *c, const gchar *uri);
#endif

void sfb_emit(sfb_client *c, sfb_event_kind kind,
	      const char *a, const char *b, const char *c_, const char *d,
	      int64_t n1, int64_t n2, void *ptr);

/* teardown helpers implemented in the respective files */
void sfb_transports_shutdown(sfb_client *c);
void sfb_timers_shutdown(sfb_client *c);
void sfb_dns_shutdown(sfb_client *c);
void sfb_buddies_free(sfb_client *c);
void sfb_chats_free(sfb_client *c);

#ifdef SFB_RDP
/* the viewer of a screen over RDP gives its current picture again */
void sfb_appshare_refresh(struct sipe_media_call *call);
void sfb_appshare_control(struct sipe_media_call *call, gboolean want);
void sfb_appshare_input(struct sipe_media_call *call, int kind, int x, int y, int value);
/* shows the picture from the line that carries it now (video or RDP) */
void sfb_appshare_follow(struct sipe_media_call *call);
/* the video of this screen never came: if RDP did not help, next time RDP alone */
void sfb_appshare_video_silent(struct sipe_media_call *call);
/* sfb-media.c: tell when the next video picture comes, and that it has come */
void sfb_media_watch_video(struct sipe_media_call *call);
void sfb_appshare_video_came(struct sipe_media_call *call);
/* our screen: the video line was declined, FALSE if there is no RDP line; the video line is taken */
gboolean sfb_appshare_show_over_rdp(struct sipe_media_call *call);
void sfb_appshare_shown_as_video(struct sipe_media_call *call);
/* any thread, the call may be gone: sfb_screen_over_rdp(), sfb_screen_frame() */
gboolean sfb_appshare_wants_picture(void *call);
gboolean sfb_appshare_picture(void *call, const guint8 *bgrx, gsize stride, guint w, guint h);
void sfb_appshare_picture_came(struct sipe_media_call *call);
/* the roster was read; the conversation is over; our viewer's call is over, or the user ended it */
void sfb_appshare_meeting_check(sfb_client *c, struct sfb_chat *chat);
void sfb_appshare_meeting_closed(sfb_client *c, struct sfb_chat *chat);
void sfb_appshare_meeting_ended(sfb_client *c, struct sipe_media_call *call, gboolean by_user);
/* the user wants to see it */
void sfb_appshare_meeting_join(struct sipe_media_call *call);
/* sfb-media.c: this call will show the screen of a meeting; offers it to the user */
void sfb_media_meeting_offer(struct sipe_media_call *call, gboolean again);
void sfb_media_meeting_drop(struct sipe_media_call *call);
/* sfb-media.c: ICE found no way for this stream; is the sharing call active now? */
gboolean sfb_media_stream_failed(struct sipe_media_stream *stream);
void sfb_media_share_check(struct sipe_media_call *call);
#endif

/* HTML -> plain text, g_free() result */
gchar *sfb_html_to_text(const gchar *html);

#endif
