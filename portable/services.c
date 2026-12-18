/* GLib default-context DNS and one-shot timers. GPLv2+. */
#include "sfb-private.h"
#include <gio/gio.h>

struct sipe_dns_query {
	sfb_client *client;
	GCancellable *cancel;
	sipe_dns_resolved_cb callback;
	gpointer data;
	guint port;
};

static struct sipe_dns_query *query_new(struct sipe_core_public *pub,
	sipe_dns_resolved_cb callback, gpointer data)
{
	struct sipe_dns_query *q = g_new0(struct sipe_dns_query, 1);
	q->client = sfb_client_of(pub);
	q->client->dns_queries = g_list_prepend(q->client->dns_queries, q);
	q->callback = callback;
	q->data = data;
	q->cancel = g_cancellable_new();
	return q;
}

static void complete(struct sipe_dns_query *q, const gchar *host, guint port)
{
	if (q->client) {
		q->client->dns_queries = g_list_remove(q->client->dns_queries, q);
		q->client = NULL;
		q->callback(q->data, host, port);
	}
	g_object_unref(q->cancel);
	g_free(q);
}

static void service_done(GObject *source, GAsyncResult *result, gpointer data)
{
	GList *targets = g_resolver_lookup_service_finish(G_RESOLVER(source), result, NULL);
	GSrvTarget *first = targets ? targets->data : NULL;
	complete(data, first ? g_srv_target_get_hostname(first) : NULL,
		first ? g_srv_target_get_port(first) : 0);
	g_resolver_free_targets(targets);
}

struct sipe_dns_query *sipe_backend_dns_query_srv(struct sipe_core_public *pub,
	const gchar *protocol, const gchar *transport, const gchar *domain,
	sipe_dns_resolved_cb callback, gpointer data)
{
	struct sipe_dns_query *q = query_new(pub, callback, data);
	GResolver *r = g_resolver_get_default();
	g_resolver_lookup_service_async(r, protocol, transport, domain, q->cancel, service_done, q);
	g_object_unref(r);
	return q;
}

static void address_done(GObject *source, GAsyncResult *result, gpointer data)
{
	struct sipe_dns_query *q = data;
	GList *addresses = g_resolver_lookup_by_name_finish(G_RESOLVER(source), result, NULL);
	gchar *ip = addresses ? g_inet_address_to_string(addresses->data) : NULL;
	complete(q, ip, ip ? q->port : 0);
	g_free(ip);
	g_resolver_free_addresses(addresses);
}

struct sipe_dns_query *sipe_backend_dns_query_a(struct sipe_core_public *pub,
	const gchar *host, guint port, sipe_dns_resolved_cb callback, gpointer data)
{
	struct sipe_dns_query *q = query_new(pub, callback, data);
	q->port = port;
	GResolver *r = g_resolver_get_default();
	g_resolver_lookup_by_name_async(r, host, q->cancel, address_done, q);
	g_object_unref(r);
	return q;
}

void sipe_backend_dns_query_cancel(struct sipe_dns_query *q)
{
	if (!q || !q->client) return;
	q->client->dns_queries = g_list_remove(q->client->dns_queries, q);
	q->client = NULL;
	g_cancellable_cancel(q->cancel);
}

void sfb_dns_shutdown(sfb_client *c)
{
	while (c->dns_queries) sipe_backend_dns_query_cancel(c->dns_queries->data);
}

typedef struct {
	sfb_client *client;
	gpointer data;
	guint id;
} Timer;

static gboolean fire(gpointer data)
{
	Timer *timer = data;
	timer->client->timers = g_list_remove(timer->client->timers, timer);
	sipe_core_schedule_execute(timer->data);
	return G_SOURCE_REMOVE;
}

static gpointer schedule(struct sipe_core_public *pub, GSource *source, gpointer data)
{
	Timer *timer = g_new0(Timer, 1);
	timer->client = sfb_client_of(pub);
	timer->client->timers = g_list_prepend(timer->client->timers, timer);
	timer->data = data;
	g_source_set_callback(source, fire, timer, g_free);
	timer->id = g_source_attach(source, NULL);
	g_source_unref(source);
	return timer;
}

gpointer sipe_backend_schedule_seconds(struct sipe_core_public *pub, guint timeout, gpointer data)
{
	return schedule(pub, g_timeout_source_new_seconds(timeout), data);
}

gpointer sipe_backend_schedule_mseconds(struct sipe_core_public *pub, guint timeout, gpointer data)
{
	return schedule(pub, g_timeout_source_new(timeout), data);
}

void sipe_backend_schedule_cancel(struct sipe_core_public *pub, gpointer data)
{
	Timer *timer = data;
	timer->client->timers = g_list_remove(timer->client->timers, timer);
	g_source_remove(timer->id);
}

void sfb_timers_shutdown(sfb_client *c)
{
	while (c->timers) sipe_backend_schedule_cancel(NULL, c->timers->data);
}
