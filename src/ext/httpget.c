/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file httpget.c A small, bounded HTTP GET client, see httpget.h
 *
 * Connect (purple_proxy_connect or purple_ssl_connect), write the request
 * (a few hundred bytes) while watching for WRITE, then watch READ and hand
 * every byte to the response receiver of core/http_get.c, which decides
 * about head, redirects, caps and the end.  A redirect closes the connection
 * and opens the next one in the same object.  One deadline timer covers the
 * whole exchange.  Nothing here logs a URL or a header.
 */
#include "xmpp2_internal.h"

#include <fcntl.h>
#include <string.h>
#include <errno.h>

#include "debug.h"
#include "eventloop.h"
#include "proxy.h"
#include "sslconn.h"

#include "core/http_get.h"
#include "core/http_rx.h"
#include "core/upload_http.h"
#include "ext/httpget.h"

#define X2_HTTPGET_TIMEOUT_SECS 30

/* Bytes read from the socket per call */
#define X2_HTTPGET_READ_CHUNK 16384

struct X2HttpGet {
	PurpleAccount *account;
	X2HttpGetDone done_cb;
	gpointer data;
	guint timeout_secs;

	X2HttpRx *rx;                     /* the response, and the URL it is for */

	PurpleProxyConnectData *connect;  /* plain: connecting */
	PurpleSslConnection *ssl;         /* https: connecting or connected */
	int fd;                           /* -1 until connected */
	guint watcher;
	guint deadline;

	char *req;                        /* request head and how much is sent */
	gsize req_len, req_off;

	gboolean starting;                /* inside the connect call */
	char *early_error;                /* failure reported while starting */
};

/* What the read loop does after the receiver spoke */
typedef enum {
	STEP_READ,      /* read on from this connection */
	STEP_NEW_CONN,  /* a redirect: a new connection was opened */
	STEP_END        /* the request has ended (and is gone) */
} Step;

/* Closes the connection and forgets the request. */
static void
get_close_conn(X2HttpGet *get)
{
	if (get->watcher != 0) {
		purple_input_remove(get->watcher);
		get->watcher = 0;
	}
	if (get->ssl != NULL) {
		purple_ssl_close(get->ssl);  /* closes the fd as well */
		get->ssl = NULL;
	} else if (get->connect != NULL) {
		purple_proxy_connect_cancel(get->connect);
		get->connect = NULL;
	} else if (get->fd >= 0) {
		close(get->fd);
	}
	get->fd = -1;
	g_free(get->req);
	get->req = NULL;
	get->req_len = get->req_off = 0;
}

static void
get_destroy(X2HttpGet *get)
{
	if (get->deadline != 0)
		purple_timeout_remove(get->deadline);
	get_close_conn(get);
	x2_http_rx_free(get->rx);
	g_free(get->early_error);
	g_free(get);
}

void
x2_http_get_cancel(X2HttpGet *get)
{
	if (get != NULL)
		get_destroy(get);
}

/*
 * Ends the request: frees it, then tells the caller.  Everything of ours is
 * gone when this returns, so callers return at once.  @a body is taken over.
 */
static void
get_finish(X2HttpGet *get, GByteArray *body, const char *error)
{
	X2HttpGetDone done = get->done_cb;
	gpointer data = get->data;
	char *msg = g_strdup(error);

	if (get->starting) {
		/* not reported by a callback before start returned */
		g_free(get->early_error);
		get->early_error = msg;
		if (body != NULL)
			g_byte_array_free(body, TRUE);
		return;
	}
	get_destroy(get);
	done(data, body, msg);
	g_free(msg);
}

static void G_GNUC_PRINTF(2, 3)
get_failf(X2HttpGet *get, const char *fmt, ...)
{
	char *msg;
	va_list ap;

	va_start(ap, fmt);
	msg = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	get_finish(get, NULL, msg);
	g_free(msg);
}

static gboolean
get_deadline_cb(gpointer data)
{
	X2HttpGet *get = data;

	get->deadline = 0;
	get_failf(get, "timed out after %u seconds", get->timeout_secs);
	return FALSE;
}

static gssize
get_recv(X2HttpGet *get, void *buf, gsize len)
{
	if (x2_http_rx_url(get->rx)->https)
		return purple_ssl_read(get->ssl, buf, len);
	return recv(get->fd, buf, len, 0);
}

static gssize
get_send(X2HttpGet *get, const void *buf, gsize len)
{
	if (x2_http_rx_url(get->rx)->https)
		return purple_ssl_write(get->ssl, buf, len);
	return send(get->fd, buf, len, MSG_NOSIGNAL);
}

static void get_io_cb(gpointer data, gint source, PurpleInputCondition cond);
static gboolean get_open(X2HttpGet *get, GError **error);

static void
get_watch(X2HttpGet *get, PurpleInputCondition cond)
{
	if (get->watcher != 0)
		purple_input_remove(get->watcher);
	get->watcher = purple_input_add(get->fd, cond, get_io_cb, get);
}

/* Acts on what the receiver says. */
static Step
get_step(X2HttpGet *get, X2HttpRxState st)
{
	GError *err = NULL;

	switch (st) {
	case X2_HTTP_RX_MORE:
		return STEP_READ;
	case X2_HTTP_RX_DONE:
		get_finish(get, x2_http_rx_take_body(get->rx), NULL);
		return STEP_END;
	case X2_HTTP_RX_REDIRECT:
		/* the receiver switches to the target; drop the old connection */
		x2_http_rx_follow(get->rx);
		get_close_conn(get);
		if (get_open(get, &err))
			return STEP_NEW_CONN;
		get_failf(get, "redirect failed: %s", err->message);
		g_error_free(err);
		return STEP_END;
	default:
		get_failf(get, "%s", x2_http_rx_error(get->rx));
		return STEP_END;
	}
}

/* Reads what the server sends.  FALSE when the request has ended. */
static gboolean
get_read(X2HttpGet *get)
{
	guchar tmp[X2_HTTPGET_READ_CHUNK];

	for (;;) {
		gssize n = get_recv(get, tmp, sizeof(tmp));

		if (n < 0 && x2_upload_io_retry(errno))
			return TRUE;
		if (n < 0) {
			get_failf(get, "connection failed: %s", g_strerror(errno));
			return FALSE;
		}
		if (n == 0) {
			get_step(get, x2_http_rx_eof(get->rx));
			return FALSE;
		}
		switch (get_step(get, x2_http_rx_feed(get->rx, tmp, (gsize)n))) {
		case STEP_END:
			return FALSE;
		case STEP_NEW_CONN:
			return TRUE;  /* leave the old fd alone */
		case STEP_READ:
			break;
		}
	}
}

/* Writes the request.  FALSE when the request has ended. */
static gboolean
get_write(X2HttpGet *get)
{
	while (get->req_off < get->req_len) {
		gssize n = get_send(get, get->req + get->req_off,
		                    get->req_len - get->req_off);

		if (n < 0 && x2_upload_io_retry(errno))
			return TRUE;
		if (n < 0) {
			get_failf(get, "could not send the request: %s",
			          g_strerror(errno));
			return FALSE;
		}
		get->req_off += (gsize)n;
	}
	/* all sent: only the answer is left */
	get_watch(get, PURPLE_INPUT_READ);
	return TRUE;
}

static void
get_io_cb(gpointer data, gint source, PurpleInputCondition cond)
{
	X2HttpGet *get = data;

	if ((cond & PURPLE_INPUT_WRITE) && get->req_off < get->req_len &&
	    !get_write(get))
		return;
	if (cond & PURPLE_INPUT_READ)
		get_read(get);
}

/* The connection is up: send the request. */
static void
get_connected(X2HttpGet *get, int fd)
{
	int flags = fcntl(fd, F_GETFL);

	get->fd = fd;
	if (flags >= 0)
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	get_watch(get, PURPLE_INPUT_READ | PURPLE_INPUT_WRITE);
}

static void
get_connect_cb(gpointer data, gint source, const gchar *error_message)
{
	X2HttpGet *get = data;

	get->connect = NULL;
	if (source < 0) {
		get_failf(get, "could not connect: %s",
		          error_message ? error_message : "unknown error");
		return;
	}
	get_connected(get, source);
}

static void
get_ssl_connect_cb(gpointer data, PurpleSslConnection *gsc,
                   PurpleInputCondition cond)
{
	X2HttpGet *get = data;

	get->ssl = gsc;
	get_connected(get, gsc->fd);
}

static void
get_ssl_error_cb(PurpleSslConnection *gsc, PurpleSslErrorType error,
                 gpointer data)
{
	X2HttpGet *get = data;

	/* libpurple frees the connection once we return */
	get->ssl = NULL;
	get_failf(get, "could not make a secure connection: %s",
	          purple_ssl_strerror(error));
}

/* Connects to the URL of the receiver and queues the request. */
static gboolean
get_open(X2HttpGet *get, GError **error)
{
	const X2UploadUrl *u = x2_http_rx_url(get->rx);

	if (u->https && !purple_ssl_is_supported()) {
		g_set_error_literal(error, X2_UPLOAD_ERROR, X2_UPLOAD_ERROR_URL,
		                    "this build of libpurple has no TLS support");
		return FALSE;
	}
	get->fd = -1;
	get->req = x2_http_get_request(u, "purple-xmpp2/" XMPP2_VERSION,
	                               "image/*");
	get->req_len = strlen(get->req);
	get->req_off = 0;

	get->starting = TRUE;
	if (u->https)
		get->ssl = purple_ssl_connect(get->account, u->host, u->port,
		                              get_ssl_connect_cb, get_ssl_error_cb,
		                              get);
	else
		get->connect = purple_proxy_connect(NULL, get->account, u->host,
		                                    u->port, get_connect_cb, get);
	get->starting = FALSE;

	if (get->early_error != NULL ||
	    (get->ssl == NULL && get->connect == NULL && get->fd < 0)) {
		g_set_error(error, X2_UPLOAD_ERROR, X2_UPLOAD_ERROR_URL,
		            "could not connect: %s",
		            get->early_error ? get->early_error : "unknown error");
		/* a connection that failed under us is already gone */
		get->ssl = NULL;
		get->connect = NULL;
		g_free(get->early_error);
		get->early_error = NULL;
		get_close_conn(get);
		return FALSE;
	}
	return TRUE;
}

X2HttpGet *
x2_http_get_start(PurpleAccount *account, const char *url,
                  const X2HttpGetOpts *opts, X2HttpGetDone done,
                  gpointer data, GError **error)
{
	X2HttpGet *get;
	X2HttpRxOpts rxo = { 0 };
	X2UploadUrl parsed;

	g_return_val_if_fail(account != NULL && url != NULL, NULL);
	g_return_val_if_fail(opts != NULL && done != NULL, NULL);

	if (!x2_upload_url_parse(url, &parsed, error))
		return NULL;
	if (!parsed.https && !opts->allow_http) {
		g_set_error_literal(error, X2_UPLOAD_ERROR, X2_UPLOAD_ERROR_URL,
		                    "unencrypted URL refused");
		x2_upload_url_clear(&parsed);
		return NULL;
	}
	if (!opts->allow_local && x2_upload_host_is_local(parsed.host)) {
		g_set_error_literal(error, X2_UPLOAD_ERROR, X2_UPLOAD_ERROR_URL,
		                    "local or private host refused");
		x2_upload_url_clear(&parsed);
		return NULL;
	}
	rxo.allow_http = opts->allow_http;
	rxo.allow_local = opts->allow_local;
	rxo.max_body = opts->max_body;
	rxo.type_ok = opts->type_ok;
	rxo.max_redirects = opts->max_redirects;

	get = g_new0(X2HttpGet, 1);
	get->account = account;
	get->done_cb = done;
	get->data = data;
	get->fd = -1;
	get->timeout_secs = opts->timeout_secs ? opts->timeout_secs
	                                       : X2_HTTPGET_TIMEOUT_SECS;
	get->rx = x2_http_rx_new(&parsed, &rxo);
	x2_upload_url_clear(&parsed);

	if (!get_open(get, error)) {
		get_destroy(get);
		return NULL;
	}
	get->deadline = purple_timeout_add_seconds(get->timeout_secs,
	                                           get_deadline_cb, get);
	return get;
}
