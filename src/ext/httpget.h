/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file httpget.h A small, bounded HTTP GET client
 *
 * One GET over purple_ssl_connect() (https, libpurple's certificate
 * verification, the URL host is the SNI and verification name, the
 * account's proxy settings apply) or purple_proxy_connect() (http, only if
 * the caller allows it), non-blocking and driven by purple_input_add().
 * Unlike libpurple's own URL fetcher it follows only a few redirects and
 * never to a scheme the caller does not allow, refuses encodings it cannot
 * decode, stops at once on a status, a content type or a length it does not
 * want (before the body is read), caps the body while it streams in, and
 * has a deadline.  The pieces without I/O are in core/http_get.c and
 * core/http_rx.c.
 */
#ifndef XMPP2_EXT_HTTPGET_H_
#define XMPP2_EXT_HTTPGET_H_

#include <glib.h>
#include "account.h"

typedef struct X2HttpGet X2HttpGet;

typedef struct {
	gboolean allow_http;     /* also fetch (and follow to) http:// URLs */
	gboolean allow_local;    /* also fetch (and follow to) local and private
	                          * hosts: tests only, see core/http_get.h */
	guint64 max_body;        /* bytes; more fails the request */
	/* Content-Type vetting before the body is read; NULL accepts any.
	 * The type is lower case without parameters, NULL when absent. */
	gboolean (*type_ok)(const char *content_type);
	guint timeout_secs;      /* whole request, 0 for the default (30) */
	guint max_redirects;     /* 0 for the default (3) */
} X2HttpGetOpts;

/**
 * Called once when the request ends, never before x2_http_get_start()
 * returned.  @a body is the whole body (the callee frees it with
 * g_byte_array_free(body, TRUE)) or NULL with @a error set (for the debug
 * log: no URL in it).  The X2HttpGet is gone when this is called.
 */
typedef void (*X2HttpGetDone)(gpointer data, GByteArray *body,
                              const char *error);

/**
 * Starts the GET of @a url (absolute http or https, see
 * x2_upload_url_parse()).
 *
 * @return The request in flight, or NULL with @a error set (no callback
 *         follows).
 */
X2HttpGet *x2_http_get_start(PurpleAccount *account, const char *url,
                             const X2HttpGetOpts *opts, X2HttpGetDone done,
                             gpointer data, GError **error);

/** Aborts the request and closes the connection, no callback follows. */
void x2_http_get_cancel(X2HttpGet *get);

#endif /* XMPP2_EXT_HTTPGET_H_ */
