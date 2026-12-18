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
#endif
	int64_t next_search_token;
};

/* serial queue that runs the SIPE core and all backend callbacks */
#ifndef SFB_PORTABLE
dispatch_queue_t sfb_queue(void);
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

/* HTML -> plain text, g_free() result */
gchar *sfb_html_to_text(const gchar *html);

#endif
