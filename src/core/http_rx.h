/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file http_rx.h Receiver of one HTTP GET response (pure logic)
 *
 * The state machine behind the GET client of ext/httpget.c, without sockets:
 * built on the head parser, the chunked decoder and the redirect rules of
 * core/http_get.c, so it is unit tested by feeding responses in odd pieces.
 */
#ifndef XMPP2_CORE_HTTP_RX_H_
#define XMPP2_CORE_HTTP_RX_H_

#include <glib.h>

#include "http_get.h"

/** Default number of redirects followed. */
#define X2_HTTP_RX_MAX_REDIRECTS 3

typedef struct {
	gboolean allow_http;     /* follow redirects to http:// URLs */
	gboolean allow_local;    /* follow redirects to local and private hosts */
	guint64 max_body;        /* bytes; a longer body fails */
	/* Content-Type vetting before the body is read; NULL accepts any.
	 * The type is lower case without parameters, NULL when absent. */
	gboolean (*type_ok)(const char *content_type);
	guint max_redirects;     /* 0 for ::X2_HTTP_RX_MAX_REDIRECTS */
} X2HttpRxOpts;

typedef enum {
	X2_HTTP_RX_MORE,      /* feed more */
	X2_HTTP_RX_REDIRECT,  /* connect to x2_http_rx_target(), then x2_http_rx_follow() */
	X2_HTTP_RX_DONE,      /* the body is complete: x2_http_rx_take_body() */
	X2_HTTP_RX_FAIL       /* x2_http_rx_error() says why (no URL in it) */
} X2HttpRxState;

typedef struct X2HttpRx X2HttpRx;

/**
 * Receiver of the response to a GET of @a url: head parsing, status,
 * redirects (at most opts.max_redirects, never to http unless allowed,
 * so no downgrade), refusal of encodings, of a type or a Content-Length the
 * caller does not want (before any body is read), the body cap while
 * it streams in (with Content-Length, chunked, or until the connection
 * closes) and the end of the response.  The caller moves the bytes and
 * obeys the states; after DONE, FAIL or a redirect the receiver wants no
 * more data.
 */
X2HttpRx *x2_http_rx_new(const X2UploadUrl *url, const X2HttpRxOpts *opts);
void x2_http_rx_free(X2HttpRx *rx);

/** Bytes from the server. */
X2HttpRxState x2_http_rx_feed(X2HttpRx *rx, const guchar *data, gsize len);

/** The server closed the connection. */
X2HttpRxState x2_http_rx_eof(X2HttpRx *rx);

/** The URL the receiver is waiting for the response of. */
const X2UploadUrl *x2_http_rx_url(const X2HttpRx *rx);

/** The redirect target, valid after X2_HTTP_RX_REDIRECT. */
const X2UploadUrl *x2_http_rx_target(const X2HttpRx *rx);

/** Starts over for the redirect target (a new connection). */
void x2_http_rx_follow(X2HttpRx *rx);

/** The body after X2_HTTP_RX_DONE; the caller frees it. */
GByteArray *x2_http_rx_take_body(X2HttpRx *rx);

/** What went wrong after X2_HTTP_RX_FAIL. */
const char *x2_http_rx_error(const X2HttpRx *rx);

#endif /* XMPP2_CORE_HTTP_RX_H_ */
