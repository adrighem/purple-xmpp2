/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file directtls.c XEP-0368 direct TLS via SRV (libpurple glue)
 *
 * Takes over jabber_stream_connect() (X2Ext::connect) when no connect
 * server is configured and the account option is on: looks up
 * _xmpps-client._tcp, then _xmpp-client._tcp, merges both answers
 * (core/srvmerge.c: by priority, direct TLS first on a tie) and tries the
 * targets in order.  A direct TLS target is a TCP connect to the SRV
 * target followed by purple_ssl_connect_with_host_fd() with the XMPP
 * domain as host: libpurple sends it as SNI and verifies the certificate
 * against it, never against the SRV target name (ARCHITECTURE 7.10, 8).
 * A STARTTLS target goes to the inherited stream code unchanged.  A failed
 * TCP connect or TLS handshake moves on to the next target; a rejected
 * certificate stops (the user or the verifier said no).  When every target
 * failed, the domain on the "port" option is tried as before.
 *
 * Every attempt keeps its pending work in js->srv_query_data,
 * js->connect_data or js->gsc, so jabber_close() and
 * jabber_transport_close() (XEP-0198 resumption) cancel it.  The resumption
 * path calls jabber_stream_connect() again and so uses the same order.
 *
 * ALPN "xmpp-client" (XEP-0368 section 3) cannot be set through the
 * libpurple 2 SSL API; servers do not require it.
 */
#include "xmpp2_internal.h"

#include <unistd.h>

#include "accountopt.h"
#include "debug.h"
#include "dnssrv.h"
#include "proxy.h"
#include "sslconn.h"

#include "core/srvmerge.h"
#include "ext/ext.h"

#define X2_DBG "xmpp2-directtls"
#define OPT_DIRECT_TLS "direct_tls_srv"

#ifdef XMPP2_TEST_HOOKS
/* Test hook (cmake -DXMPP2_TEST_HOOKS=ON only): replaces both SRV answers,
 * see x2_srv_parse_override() (tests/integration/test_directtls.sh). */
#define SRV_ENV "XMPP2_TEST_SRV"
#endif

typedef struct {
	GArray *tls;            /* X2SrvTarget of the _xmpps-client lookup */
	GPtrArray *targets;     /* merged order, NULL until both lookups ended */
	guint next;             /* index of the next target to try */
	char *cur_host;         /* target being tried, for the log */
	guint16 cur_port;
	gboolean cur_tls;       /* it is a direct TLS target */
	gboolean tried_default; /* the domain:port fallback was tried */
	PurpleSslErrorType ssl_error; /* last TLS failure */
	gboolean ssl_failed;
} DirectTlsState;

extern const X2Ext x2_ext_directtls;

static DirectTlsState *
state_get(JabberStream *js)
{
	return x2_ext_get_priv(js, &x2_ext_directtls);
}

static void
targets_clear(GArray *a)
{
	guint i;

	if (a == NULL)
		return;
	for (i = 0; i < a->len; i++)
		g_free(g_array_index(a, X2SrvTarget, i).host);
	g_array_free(a, TRUE);
}

static void
state_reset(DirectTlsState *st)
{
	targets_clear(st->tls);
	st->tls = NULL;
	if (st->targets != NULL)
		g_ptr_array_unref(st->targets);
	st->targets = NULL;
	st->next = 0;
	g_free(st->cur_host);
	st->cur_host = NULL;
	st->cur_tls = FALSE;
	st->tried_default = FALSE;
	st->ssl_failed = FALSE;
}

static void
directtls_stream_new(JabberStream *js)
{
	x2_ext_set_priv(js, &x2_ext_directtls, g_new0(DirectTlsState, 1));
}

static void
directtls_stream_free(JabberStream *js)
{
	DirectTlsState *st = state_get(js);

	if (st != NULL) {
		state_reset(st);
		g_free(st);
	}
	x2_ext_set_priv(js, &x2_ext_directtls, NULL);
}

static void
directtls_account_options(GList **opts)
{
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Use Direct TLS via SRV when available"), OPT_DIRECT_TLS,
		TRUE));
}

static void try_next(JabberStream *js);

/* Every target failed: report like the inherited path would. */
static void
give_up(JabberStream *js)
{
	DirectTlsState *st = state_get(js);

	purple_debug_warning(X2_DBG, "no connection target left\n");
	if (st->ssl_failed)
		jabber_ssl_connect_failure(NULL, st->ssl_error, js->gc);
	else
		jabber_stream_lost(js, _("Unable to connect"));
}

static void
tls_connected_cb(gpointer data, PurpleSslConnection *gsc,
                 PurpleInputCondition cond)
{
	PurpleConnection *gc = data;
	JabberStream *js = purple_connection_get_protocol_data(gc);
	DirectTlsState *st = state_get(js);

	purple_debug_info(X2_DBG, "connected to %s:%u (direct TLS)\n",
	                  st->cur_host, st->cur_port);
	jabber_login_callback_ssl(data, gsc, cond);
}

static void
tls_failed_cb(PurpleSslConnection *gsc, PurpleSslErrorType error,
              gpointer data)
{
	PurpleConnection *gc = data;
	JabberStream *js;
	DirectTlsState *st;

	g_return_if_fail(PURPLE_CONNECTION_IS_VALID(gc));
	js = purple_connection_get_protocol_data(gc);
	st = state_get(js);
	/* libpurple closes gsc after this callback */
	js->gsc = NULL;

	purple_debug_warning(X2_DBG, "direct TLS to %s:%u failed: %s\n",
	                     st->cur_host, st->cur_port,
	                     purple_ssl_strerror(error));
	/* A rejected certificate is final: the next target would carry the
	 * same domain and the same answer. */
	if (error == PURPLE_SSL_CERTIFICATE_INVALID) {
		jabber_ssl_connect_failure(NULL, error, gc);
		return;
	}
	st->ssl_failed = TRUE;
	st->ssl_error = error;
	try_next(js);
}

static void
tcp_connected_cb(gpointer data, gint source, const gchar *error)
{
	PurpleConnection *gc = data;
	JabberStream *js = purple_connection_get_protocol_data(gc);
	DirectTlsState *st = state_get(js);

	js->connect_data = NULL;
	if (source < 0) {
		purple_debug_warning(X2_DBG, "connect to %s:%u failed: %s\n",
		                     st->cur_host, st->cur_port,
		                     error ? error : "?");
		try_next(js);
		return;
	}
	if (!st->cur_tls) {
		purple_debug_info(X2_DBG, "connected to %s:%u (STARTTLS)\n",
		                  st->cur_host, st->cur_port);
		jabber_login_callback(data, source, NULL);
		return;
	}
	/* SNI and certificate check against the XMPP domain (certificate_CN
	 * is the domain here: no connect server is configured). */
	js->gsc = purple_ssl_connect_with_host_fd(
		purple_connection_get_account(gc), source, tls_connected_cb,
		tls_failed_cb, js->certificate_CN, gc);
	if (js->gsc == NULL) {
		close(source);
		try_next(js);
	}
}

static gboolean
connect_to(JabberStream *js, const char *host, guint16 port, gboolean tls)
{
	DirectTlsState *st = state_get(js);

	g_free(st->cur_host);
	st->cur_host = g_strdup(host);
	st->cur_port = port;
	st->cur_tls = tls;
	purple_debug_info(X2_DBG, "trying %s:%u (%s)\n", host, port,
	                  tls ? "direct TLS" : "STARTTLS");
	g_free(js->serverFQDN);
	js->serverFQDN = g_strdup(purple_ip_address_is_valid(host)
	                          ? js->user->domain : host);
	js->connect_data = purple_proxy_connect(js->gc,
		purple_connection_get_account(js->gc), host, port,
		tcp_connected_cb, js->gc);
	return js->connect_data != NULL;
}

static void
try_next(JabberStream *js)
{
	DirectTlsState *st = state_get(js);

	while (st->targets != NULL && st->next < st->targets->len) {
		const X2SrvTarget *t = g_ptr_array_index(st->targets,
		                                         st->next++);

		if (connect_to(js, t->host, t->port, t->direct_tls))
			return;
	}
	if (!st->tried_default) {
		int port = purple_account_get_int(
			purple_connection_get_account(js->gc), "port", 5222);

		/* As the inherited path: the domain itself, no SRV */
		st->tried_default = TRUE;
		if (port > 0 && port <= 65535 &&
		    connect_to(js, js->user->domain, (guint16)port, FALSE))
			return;
	}
	give_up(js);
}

static GArray *
from_srv(PurpleSrvResponse *resp, int results)
{
	GArray *a = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	int i;

	for (i = 0; i < results; i++) {
		X2SrvTarget t = { 0 };

		if (resp[i].port <= 0 || resp[i].port > 65535)
			continue;
		t.host = g_strdup(resp[i].hostname);
		t.port = (guint16)resp[i].port;
		t.priority = (guint16)CLAMP(resp[i].pref, 0, 65535);
		t.weight = (guint16)CLAMP(resp[i].weight, 0, 65535);
		g_array_append_val(a, t);
	}
	return a;
}

static void
start_targets(JabberStream *js, GArray *tls, GArray *plain)
{
	DirectTlsState *st = state_get(js);

	st->targets = x2_srv_merge((X2SrvTarget *)(void *)tls->data, tls->len,
	                           (X2SrvTarget *)(void *)plain->data,
	                           plain->len);
	purple_debug_info(X2_DBG, "%u direct TLS and %u STARTTLS records, "
	                  "%u targets\n", tls->len, plain->len,
	                  st->targets->len);
	try_next(js);
}

static void
plain_resolved_cb(PurpleSrvResponse *resp, int results, gpointer data)
{
	JabberStream *js = data;
	DirectTlsState *st = state_get(js);
	GArray *plain = from_srv(resp, results);

	js->srv_query_data = NULL;
	g_free(resp);
	start_targets(js, st->tls, plain);
	targets_clear(plain);
}

static void
tls_resolved_cb(PurpleSrvResponse *resp, int results, gpointer data)
{
	JabberStream *js = data;
	DirectTlsState *st = state_get(js);
	PurpleSrvTxtQueryData *q;

	js->srv_query_data = NULL;
	st->tls = from_srv(resp, results);
	g_free(resp);
	/* Sequential lookups: the inherited code cancels one query only. */
	q = purple_srv_resolve_account(purple_connection_get_account(js->gc),
	                               "xmpp-client", "tcp", js->user->domain,
	                               plain_resolved_cb, js);
	/* NULL: the callback already ran (or will not); never overwrite a
	 * query it may have started. */
	if (q != NULL)
		js->srv_query_data = q;
}

#ifdef XMPP2_TEST_HOOKS
static gboolean
test_override(JabberStream *js)
{
	const char *spec = g_getenv(SRV_ENV);
	GArray *tls, *plain;

	if (spec == NULL || *spec == '\0')
		return FALSE;
	tls = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	plain = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	if (!x2_srv_parse_override(spec, tls, plain))
		purple_debug_error(X2_DBG, "bad %s, ignored\n", SRV_ENV);
	purple_debug_info(X2_DBG, "SRV answers from %s\n", SRV_ENV);
	start_targets(js, tls, plain);
	targets_clear(tls);
	targets_clear(plain);
	return TRUE;
}
#endif

static gboolean
directtls_connect(JabberStream *js)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	DirectTlsState *st = state_get(js);
	PurpleSrvTxtQueryData *q;

	if (st == NULL ||
	    !purple_account_get_bool(account, OPT_DIRECT_TLS, TRUE) ||
	    !purple_ssl_is_supported())
		return FALSE;

	state_reset(st);
#ifdef XMPP2_TEST_HOOKS
	if (test_override(js))
		return TRUE;
#endif
	q = purple_srv_resolve_account(account, "xmpps-client", "tcp",
	                               js->user->domain, tls_resolved_cb, js);
	if (q != NULL)
		js->srv_query_data = q;
	return TRUE;
}

const X2Ext x2_ext_directtls = {
	.name = "directtls",
	.account_options = directtls_account_options,
	.stream_new = directtls_stream_new,
	.stream_free = directtls_stream_free,
	.connect = directtls_connect,
};
