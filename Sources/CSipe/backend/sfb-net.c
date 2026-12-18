/*
 * macOS backend for the SIPE core: TCP/TLS transport (Network.framework),
 * DNS SRV/A (dnssd + getaddrinfo), timers (GCD). GPLv2+.
 */
#include "sfb-private.h"

#include <Network/Network.h>
#include <arpa/inet.h>
#include <dns_sd.h>
#include <netdb.h>
#include <errno.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* transport                                                           */
/* ------------------------------------------------------------------ */

#define BUFFER_SIZE_INCREMENT 4096

struct sfb_transport {
	struct sipe_transport_connection public; /* must be first */
	sfb_client *client;
	nw_connection_t conn;
	transport_connected_cb *connected;
	transport_input_cb *input;
	transport_error_cb *error;
	gboolean is_valid;       /* FALSE after disconnect requested */
	gboolean ready;
	int timers;              /* pending dispatch_after blocks: the last one frees t if cancelled meanwhile */
	gboolean cancelled;
	gboolean viable;
	unsigned viability;      /* bumped on each viability change, so a stale check does nothing */
	gchar *local_ip;
};

/* TCP connect plus TLS handshake; a host that accepts TCP but never answers TLS
 * would otherwise keep sign-in hanging indefinitely. */
#define SFB_CONNECT_TIMEOUT_SEC 20

/* A dead connection must be noticed within about a minute: the server already
 * shows the user offline, while the client would wait for the SIP keepalive
 * (minutes) and then for TCP to give up (more minutes). */
#define SFB_KEEPALIVE_IDLE_SEC 20
#define SFB_KEEPALIVE_INTERVAL_SEC 10
#define SFB_KEEPALIVE_COUNT 3
#define SFB_DROP_UNACKED_SEC 45
/* How long the network may be gone before the connection is given up. */
#define SFB_NOT_VIABLE_SEC 10

#define T(conn) ((struct sfb_transport *)(conn))

static void transport_destroy(struct sfb_transport *t)
{
	g_free(t->public.buffer);
	g_free(t->local_ip);
	if (t->conn) nw_release(t->conn);
	g_free(t);
}

static void transport_fail(struct sfb_transport *t, const char *msg)
{
	if (!t->is_valid) return;
	SIPE_DEBUG_ERROR("transport error: %s", msg);
	t->error(&t->public, msg);
}

/* Runs body on the transport queue after a delay, unless t was cancelled meanwhile. */
static void transport_after(struct sfb_transport *t, int seconds, void (^body)(void))
{
	t->timers++;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t) seconds * NSEC_PER_SEC),
		       sfb_queue(), ^{
		t->timers--;
		if (t->cancelled) { if (!t->timers) transport_destroy(t); return; }
		body();
	});
}

/* Human-readable text for Network.framework errors (g_free result). */
static gchar *nw_error_text(nw_error_t error, const char *fallback)
{
	if (!error) return g_strdup(fallback);
	int code = nw_error_get_error_code(error);
	switch (nw_error_get_error_domain(error)) {
	case nw_error_domain_tls:
		if (code == -9808 || code == -9813 || code == -9807 || code == -9814 || code == -9812)
			return g_strdup_printf("The server certificate failed verification (%d). "
					       "Install the organization's root certificate in Keychain "
					       "and mark it as trusted.", code);
		return g_strdup_printf("TLS error (%d)", code);
	case nw_error_domain_dns:
		return g_strdup_printf("The server was not found in DNS (%d)", code);
	case nw_error_domain_posix:
		if (code == ECONNREFUSED) return g_strdup("The server refused the connection");
		if (code == ETIMEDOUT) return g_strdup("The server does not answer");
		return g_strdup_printf("%s: %s", fallback, g_strerror(code));
	default:
		return g_strdup_printf("%s (%d)", fallback, code);
	}
}

static void transport_receive(struct sfb_transport *t)
{
	nw_connection_receive(t->conn, 1, 64 * 1024,
		^(dispatch_data_t content, SIPE_UNUSED_PARAMETER nw_content_context_t ctx,
		  bool is_complete, nw_error_t error) {
		if (!t->is_valid) return;

		if (content) {
			struct sipe_transport_connection *conn = &t->public;
			size_t len = dispatch_data_get_size(content);
			if (conn->buffer_length < conn->buffer_used + len + 1) {
				conn->buffer_length = conn->buffer_used + len + 1 + BUFFER_SIZE_INCREMENT;
				conn->buffer = g_realloc(conn->buffer, conn->buffer_length);
			}
			dispatch_data_apply(content, ^bool(SIPE_UNUSED_PARAMETER dispatch_data_t region,
							   SIPE_UNUSED_PARAMETER size_t offset,
							   const void *buffer, size_t size) {
				memcpy(conn->buffer + conn->buffer_used, buffer, size);
				conn->buffer_used += size;
				return true;
			});
			conn->buffer[conn->buffer_used] = '\0';
			t->input(conn);
			if (!t->is_valid) return; /* core may disconnect from input */
		}

		if (error) {
			transport_fail(t, "Read error");
		} else if (is_complete && !content) {
			transport_fail(t, "Server has disconnected");
		} else if (is_complete) {
			transport_fail(t, "Server has disconnected");
		} else {
			transport_receive(t);
		}
	});
}

static void transport_capture_local(struct sfb_transport *t)
{
	nw_path_t path = nw_connection_copy_current_path(t->conn);
	if (!path) return;
	nw_endpoint_t local = nw_path_copy_effective_local_endpoint(path);
	if (local) {
		const struct sockaddr *sa = nw_endpoint_get_address(local);
		char buf[INET6_ADDRSTRLEN] = "";
		if (sa && sa->sa_family == AF_INET)
			inet_ntop(AF_INET, &((const struct sockaddr_in *) sa)->sin_addr, buf, sizeof buf);
		else if (sa && sa->sa_family == AF_INET6)
			inet_ntop(AF_INET6, &((const struct sockaddr_in6 *) sa)->sin6_addr, buf, sizeof buf);
		g_free(t->local_ip);
		t->local_ip = g_strdup(buf);
		t->public.client_port = nw_endpoint_get_port(local);
		nw_release(local);
	}
	nw_release(path);
}

struct sipe_transport_connection *sipe_backend_transport_connect(struct sipe_core_public *sipe_public,
								 const sipe_connect_setup *setup)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_transport *t = g_new0(struct sfb_transport, 1);
	char port[8];

	SIPE_DEBUG_INFO("transport_connect - hostname: %s port: %d type: %d",
			setup->server_name, setup->server_port, setup->type);

	t->public.type = setup->type;
	t->public.user_data = setup->user_data;
	t->client = c;
	t->connected = setup->connected;
	t->input = setup->input;
	t->error = setup->error;
	t->is_valid = TRUE;
	c->transports = g_list_prepend(c->transports, t);

	g_snprintf(port, sizeof port, "%u", setup->server_port);
	nw_endpoint_t endpoint = nw_endpoint_create_host(setup->server_name, port);

	nw_parameters_configure_protocol_block_t tcp_options = ^(nw_protocol_options_t tcp) {
		nw_tcp_options_set_enable_keepalive(tcp, true);
		nw_tcp_options_set_keepalive_idle_time(tcp, SFB_KEEPALIVE_IDLE_SEC);
		nw_tcp_options_set_keepalive_interval(tcp, SFB_KEEPALIVE_INTERVAL_SEC);
		nw_tcp_options_set_keepalive_count(tcp, SFB_KEEPALIVE_COUNT);
		nw_tcp_options_set_retransmit_connection_drop_time(tcp, SFB_DROP_UNACKED_SEC);
	};
	nw_parameters_t params;
	if (setup->type == SIPE_TRANSPORT_TLS) {
		/* System trust store: install the corporate root CA in Keychain if needed. */
		params = nw_parameters_create_secure_tcp(NW_PARAMETERS_DEFAULT_CONFIGURATION, tcp_options);
	} else if (setup->type == SIPE_TRANSPORT_TCP) {
		params = nw_parameters_create_secure_tcp(NW_PARAMETERS_DISABLE_PROTOCOL, tcp_options);
	} else {
		nw_release(endpoint);
		setup->error(&t->public, "Unsupported transport type");
		sipe_backend_transport_disconnect(&t->public);
		return NULL;
	}

	t->conn = nw_connection_create(endpoint, params);
	nw_release(endpoint);
	nw_release(params);
	nw_connection_set_queue(t->conn, sfb_queue());

	nw_connection_set_state_changed_handler(t->conn, ^(nw_connection_state_t state, nw_error_t error) {
		switch (state) {
		case nw_connection_state_waiting:
			/* no route / refused: report like libpurple would */
			if (error) {
				gchar *msg = nw_error_text(error, "Could not connect");
				transport_fail(t, msg);
				g_free(msg);
			}
			break;
		case nw_connection_state_ready:
			if (!t->is_valid) break;
			t->ready = TRUE;
			transport_capture_local(t);
			t->connected(&t->public);
			if (t->is_valid) transport_receive(t);
			break;
		case nw_connection_state_failed: {
			gchar *msg = nw_error_text(error, "Connection failed");
			transport_fail(t, msg);
			g_free(msg);
			break;
		}
		case nw_connection_state_cancelled:
			/* final state: no more callbacks reference t (except pending timers) */
			if (t->timers) t->cancelled = TRUE;
			else transport_destroy(t);
			break;
		default:
			break;
		}
	});
	/* The network under the connection went away (Wi-Fi dropped, address
	 * changed). If it does not come back soon, reconnect instead of waiting
	 * for TCP to notice. */
	t->viable = TRUE;
	nw_connection_set_viability_changed_handler(t->conn, ^(bool viable) {
		if (!t->is_valid || !t->ready) return;
		t->viable = viable;
		unsigned change = ++t->viability;
		SIPE_DEBUG_INFO("transport: connection %s", viable ? "viable again" : "not viable");
		if (viable) return;
		transport_after(t, SFB_NOT_VIABLE_SEC, ^{
			if (t->is_valid && !t->viable && t->viability == change)
				transport_fail(t, "No network connection");
		});
	});
	transport_after(t, SFB_CONNECT_TIMEOUT_SEC, ^{
		if (t->is_valid && !t->ready)
			transport_fail(t, "The server does not answer");
	});
	nw_connection_start(t->conn);
	return &t->public;
}

void sipe_backend_transport_disconnect(struct sipe_transport_connection *conn)
{
	struct sfb_transport *t = T(conn);
	if (!t || !t->is_valid) return;
	t->is_valid = FALSE;
	t->client->transports = g_list_remove(t->client->transports, t);
	if (t->conn) {
		nw_connection_cancel(t->conn); /* destroy happens in cancelled state */
	} else {
		transport_destroy(t);
	}
}

gchar *sipe_backend_transport_ip_address(struct sipe_transport_connection *conn)
{
	struct sfb_transport *t = T(conn);
	return g_strdup(t && t->local_ip ? t->local_ip : "0.0.0.0");
}

void sipe_backend_transport_message(struct sipe_transport_connection *conn, const gchar *buffer)
{
	struct sfb_transport *t = T(conn);
	if (!t || !t->is_valid || !t->conn) return;
	size_t len = strlen(buffer);
	dispatch_data_t data = dispatch_data_create(buffer, len, sfb_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
	nw_connection_send(t->conn, data, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, false,
			   ^(nw_error_t error) {
		if (error) transport_fail(t, "Write error");
	});
	dispatch_release(data);
}

void sipe_backend_transport_flush(SIPE_UNUSED_PARAMETER struct sipe_transport_connection *conn)
{
	/* Network.framework sends asynchronously; nothing buffered on our side. */
}

void sfb_transports_shutdown(sfb_client *c)
{
	while (c->transports)
		sipe_backend_transport_disconnect(c->transports->data);
}

/* ------------------------------------------------------------------ */
/* DNS                                                                 */
/* ------------------------------------------------------------------ */

struct sipe_dns_query {
	sfb_client *client;
	sipe_dns_resolved_cb callback;
	gpointer data;
	DNSServiceRef sd;
	gboolean is_valid;
	gboolean done;
	/* best SRV answer */
	gchar *target;
	guint port;
	guint priority, weight;
	gboolean have_answer;
};

static void dns_query_finish(struct sipe_dns_query *q, const gchar *host, guint port)
{
	if (q->done) return;
	q->done = TRUE;
	if (q->sd) { DNSServiceRefDeallocate(q->sd); q->sd = NULL; }
	if (q->is_valid) {
		q->client->dns_queries = g_list_remove(q->client->dns_queries, q);
		q->is_valid = FALSE;
		q->callback(q->data, host, port);
	}
	g_free(q->target);
	g_free(q);
}

static gchar *dns_name_to_string(const guint8 *rdata, guint16 rdlen, guint offset)
{
	GString *s = g_string_new(NULL);
	guint i = offset;
	while (i < rdlen && rdata[i]) {
		guint len = rdata[i++];
		if (i + len > rdlen) break;
		if (s->len) g_string_append_c(s, '.');
		g_string_append_len(s, (const gchar *) rdata + i, len);
		i += len;
	}
	return g_string_free(s, FALSE);
}

static void DNSSD_API srv_reply(SIPE_UNUSED_PARAMETER DNSServiceRef sd, DNSServiceFlags flags,
				SIPE_UNUSED_PARAMETER uint32_t iface, DNSServiceErrorType err,
				SIPE_UNUSED_PARAMETER const char *fullname,
				SIPE_UNUSED_PARAMETER uint16_t rrtype, SIPE_UNUSED_PARAMETER uint16_t rrclass,
				uint16_t rdlen, const void *rdata, SIPE_UNUSED_PARAMETER uint32_t ttl,
				void *context)
{
	struct sipe_dns_query *q = context;

	if (err == kDNSServiceErr_NoError && rdlen > 6 && (flags & kDNSServiceFlagsAdd)) {
		const guint8 *r = rdata;
		guint prio = (r[0] << 8) | r[1];
		guint weight = (r[2] << 8) | r[3];
		guint port = (r[4] << 8) | r[5];
		if (!q->have_answer || prio < q->priority ||
		    (prio == q->priority && weight > q->weight)) {
			g_free(q->target);
			q->target = dns_name_to_string(r, rdlen, 6);
			q->port = port;
			q->priority = prio;
			q->weight = weight;
			q->have_answer = TRUE;
		}
	}

	if (err != kDNSServiceErr_NoError || !(flags & kDNSServiceFlagsMoreComing)) {
		if (q->have_answer && q->target && *q->target) {
			gchar *host = g_strdup(q->target);
			guint port = q->port;
			SIPE_DEBUG_INFO("SRV answer: %s:%u", host, port);
			dns_query_finish(q, host, port);
			g_free(host);
		} else {
			dns_query_finish(q, NULL, 0);
		}
	}
}

struct sipe_dns_query *sipe_backend_dns_query_srv(struct sipe_core_public *sipe_public,
						  const gchar *protocol, const gchar *transport,
						  const gchar *domain, sipe_dns_resolved_cb callback,
						  gpointer data)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sipe_dns_query *q = g_new0(struct sipe_dns_query, 1);
	gchar *name = g_strdup_printf("_%s._%s.%s", protocol, transport, domain);

	q->client = c;
	q->callback = callback;
	q->data = data;
	q->is_valid = TRUE;
	c->dns_queries = g_list_prepend(c->dns_queries, q);

	SIPE_DEBUG_INFO("SRV query: %s", name);
	DNSServiceErrorType err = DNSServiceQueryRecord(&q->sd, kDNSServiceFlagsReturnIntermediates |
							kDNSServiceFlagsTimeout, 0, name,
							kDNSServiceType_SRV, kDNSServiceClass_IN,
							srv_reply, q);
	g_free(name);
	if (err == kDNSServiceErr_NoError)
		err = DNSServiceSetDispatchQueue(q->sd, sfb_queue());
	if (err != kDNSServiceErr_NoError) {
		/* report asynchronously: core does not expect a callback during the call */
		dispatch_async(sfb_queue(), ^{ dns_query_finish(q, NULL, 0); });
	}
	return q;
}

struct sipe_dns_query *sipe_backend_dns_query_a(struct sipe_core_public *sipe_public,
						const gchar *hostname, guint port,
						sipe_dns_resolved_cb callback, gpointer data)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sipe_dns_query *q = g_new0(struct sipe_dns_query, 1);
	gchar *host = g_strdup(hostname);

	q->client = c;
	q->callback = callback;
	q->data = data;
	q->is_valid = TRUE;
	c->dns_queries = g_list_prepend(c->dns_queries, q);

	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		struct addrinfo hints = { 0 }, *res = NULL;
		char ip[INET6_ADDRSTRLEN] = "";
		hints.ai_family = AF_INET; /* SIPE media/HTTP code expects IPv4 text */
		hints.ai_socktype = SOCK_STREAM;
		if (getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
			inet_ntop(AF_INET, &((struct sockaddr_in *) res->ai_addr)->sin_addr, ip, sizeof ip);
			freeaddrinfo(res);
		}
		g_free(host);
		gchar *result = *ip ? g_strdup(ip) : NULL;
		dispatch_async(sfb_queue(), ^{
			dns_query_finish(q, result, result ? port : 0);
			g_free(result);
		});
	});
	return q;
}

void sipe_backend_dns_query_cancel(struct sipe_dns_query *q)
{
	if (!q || !q->is_valid) return;
	q->client->dns_queries = g_list_remove(q->client->dns_queries, q);
	q->is_valid = FALSE;
	if (q->sd) {
		/* SRV: stop now and free */
		DNSServiceRefDeallocate(q->sd);
		q->sd = NULL;
		q->done = TRUE;
		g_free(q->target);
		g_free(q);
	}
	/* A query: freed by its completion block (is_valid = FALSE suppresses callback) */
}

void sfb_dns_shutdown(sfb_client *c)
{
	while (c->dns_queries)
		sipe_backend_dns_query_cancel(c->dns_queries->data);
}

/* ------------------------------------------------------------------ */
/* timers                                                              */
/* ------------------------------------------------------------------ */

struct sfb_timer {
	sfb_client *client;
	dispatch_source_t source;
	gpointer core_data;
};

static gpointer schedule(struct sipe_core_public *sipe_public, guint64 nsec, gpointer data)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_timer *tm = g_new0(struct sfb_timer, 1);
	tm->client = c;
	tm->core_data = data;
	tm->source = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, sfb_queue());
	dispatch_source_set_timer(tm->source, dispatch_time(DISPATCH_TIME_NOW, (int64_t) nsec),
				  DISPATCH_TIME_FOREVER, nsec / 100 + 1);
	dispatch_source_set_event_handler(tm->source, ^{
		/* one-shot: unregister first, core frees core_data in execute */
		c->timers = g_list_remove(c->timers, tm);
		dispatch_source_cancel(tm->source);
		dispatch_release(tm->source);
		gpointer d = tm->core_data;
		g_free(tm);
		sipe_core_schedule_execute(d);
	});
	c->timers = g_list_prepend(c->timers, tm);
	dispatch_resume(tm->source);
	return tm;
}

gpointer sipe_backend_schedule_seconds(struct sipe_core_public *sipe_public, guint timeout, gpointer data)
{
	return schedule(sipe_public, (guint64) timeout * NSEC_PER_SEC, data);
}

gpointer sipe_backend_schedule_mseconds(struct sipe_core_public *sipe_public, guint timeout, gpointer data)
{
	return schedule(sipe_public, (guint64) timeout * NSEC_PER_MSEC, data);
}

void sipe_backend_schedule_cancel(struct sipe_core_public *sipe_public, gpointer data)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_timer *tm = data;
	if (!tm) return;
	if (c) c->timers = g_list_remove(c->timers, tm);
	dispatch_source_cancel(tm->source);
	dispatch_release(tm->source);
	g_free(tm);
}

void sfb_timers_shutdown(sfb_client *c)
{
	/* core already cancelled its schedules in deallocate; drop leftovers */
	while (c->timers) {
		struct sfb_timer *tm = c->timers->data;
		c->timers = g_list_remove(c->timers, tm);
		dispatch_source_cancel(tm->source);
		dispatch_release(tm->source);
		g_free(tm);
	}
}
