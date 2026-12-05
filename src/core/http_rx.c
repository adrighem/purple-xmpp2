/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file http_rx.c Receiver of one HTTP GET response (pure logic), see
 * http_rx.h
 */
#include "http_rx.h"

#include <string.h>

struct X2HttpRx {
	X2HttpRxOpts opts;
	X2UploadUrl url;        /* what this response answers */
	X2UploadUrl next;       /* redirect target */
	guint redirects;
	GByteArray *raw;        /* response bytes until the head is complete */
	gboolean head_done;
	X2HttpHead head;
	X2HttpChunked chunked;
	GByteArray *body;
	char *error;
};

static void
url_copy(X2UploadUrl *dst, const X2UploadUrl *src)
{
	dst->https = src->https;
	dst->host = g_strdup(src->host);
	dst->port = src->port;
	dst->path = g_strdup(src->path);
}

X2HttpRx *
x2_http_rx_new(const X2UploadUrl *url, const X2HttpRxOpts *opts)
{
	X2HttpRx *rx;

	g_return_val_if_fail(url != NULL && opts != NULL, NULL);
	rx = g_new0(X2HttpRx, 1);
	rx->opts = *opts;
	if (rx->opts.max_redirects == 0)
		rx->opts.max_redirects = X2_HTTP_RX_MAX_REDIRECTS;
	url_copy(&rx->url, url);
	rx->raw = g_byte_array_new();
	return rx;
}

static void
rx_reset(X2HttpRx *rx)
{
	g_byte_array_set_size(rx->raw, 0);
	if (rx->body != NULL) {
		g_byte_array_free(rx->body, TRUE);
		rx->body = NULL;
	}
	x2_http_head_clear(&rx->head);
	rx->head_done = FALSE;
}

void
x2_http_rx_free(X2HttpRx *rx)
{
	if (rx == NULL)
		return;
	rx_reset(rx);
	g_byte_array_free(rx->raw, TRUE);
	x2_upload_url_clear(&rx->url);
	x2_upload_url_clear(&rx->next);
	g_free(rx->error);
	g_free(rx);
}

static X2HttpRxState G_GNUC_PRINTF(2, 3)
rx_fail(X2HttpRx *rx, const char *fmt, ...)
{
	va_list ap;

	g_free(rx->error);
	va_start(ap, fmt);
	rx->error = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	return X2_HTTP_RX_FAIL;
}

const char *
x2_http_rx_error(const X2HttpRx *rx)
{
	return rx->error;
}

const X2UploadUrl *
x2_http_rx_url(const X2HttpRx *rx)
{
	return &rx->url;
}

const X2UploadUrl *
x2_http_rx_target(const X2HttpRx *rx)
{
	return &rx->next;
}

void
x2_http_rx_follow(X2HttpRx *rx)
{
	g_return_if_fail(rx->next.host != NULL);
	x2_upload_url_clear(&rx->url);
	rx->url = rx->next;
	memset(&rx->next, 0, sizeof(rx->next));
	rx_reset(rx);
}

GByteArray *
x2_http_rx_take_body(X2HttpRx *rx)
{
	GByteArray *b = rx->body;

	rx->body = NULL;
	return b;
}

/* The head is complete: redirect, status, type and length decisions */
static X2HttpRxState
rx_got_head(X2HttpRx *rx)
{
	const X2HttpHead *h = &rx->head;
	int st = h->status;

	if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
		if (++rx->redirects > rx->opts.max_redirects)
			return rx_fail(rx, "too many redirects");
		x2_upload_url_clear(&rx->next);
		if (!x2_http_redirect_target(&rx->url, h->location,
		                             rx->opts.allow_http, rx->opts.allow_local,
		                             &rx->next))
			return rx_fail(rx, "redirect target unusable or not allowed");
		return X2_HTTP_RX_REDIRECT;
	}
	if (st != 200)
		return rx_fail(rx, "HTTP status %d", st);
	if (h->encoded)
		return rx_fail(rx, "content encoding not supported");
	if (rx->opts.type_ok != NULL && !rx->opts.type_ok(h->type))
		return rx_fail(rx, "content type not wanted");
	if (h->have_length && h->length > rx->opts.max_body)
		return rx_fail(rx, "body too large (%" G_GUINT64_FORMAT " bytes)",
		               h->length);
	if (h->chunked)
		x2_http_chunked_init(&rx->chunked);
	rx->body = g_byte_array_new();
	if (h->have_length && h->length == 0)
		return X2_HTTP_RX_DONE;
	return X2_HTTP_RX_MORE;
}

static X2HttpRxState
rx_body(X2HttpRx *rx, const guchar *data, gsize len)
{
	const X2HttpHead *h = &rx->head;

	if (h->chunked) {
		switch (x2_http_chunked_feed(&rx->chunked, data, len, rx->body,
		                             rx->opts.max_body)) {
		case X2_HTTP_CHUNK_MORE:
			return X2_HTTP_RX_MORE;
		case X2_HTTP_CHUNK_DONE:
			return X2_HTTP_RX_DONE;
		case X2_HTTP_CHUNK_TOO_BIG:
			return rx_fail(rx, "body too large");
		default:
			return rx_fail(rx, "malformed chunked body");
		}
	}
	if (h->have_length) {
		/* length vetted against the cap with the head; extras are ignored */
		guint64 need = h->length - rx->body->len;
		gsize take = (gsize)MIN((guint64)len, need);

		g_byte_array_append(rx->body, data, (guint)take);
		return rx->body->len >= h->length ? X2_HTTP_RX_DONE : X2_HTTP_RX_MORE;
	}
	/* no length: the body ends with the connection, so cap it here */
	if ((guint64)rx->body->len + len > rx->opts.max_body)
		return rx_fail(rx, "body too large");
	g_byte_array_append(rx->body, data, (guint)len);
	return X2_HTTP_RX_MORE;
}

X2HttpRxState
x2_http_rx_feed(X2HttpRx *rx, const guchar *data, gsize len)
{
	X2HttpRxState st;
	guchar *rest;
	gsize left;

	g_return_val_if_fail(rx != NULL, X2_HTTP_RX_FAIL);
	if (rx->head_done)
		return rx_body(rx, data, len);

	g_byte_array_append(rx->raw, data, (guint)len);
	switch (x2_http_head_parse((const char *)rx->raw->data, rx->raw->len,
	                           &rx->head)) {
	case X2_HTTP_HEAD_MORE:
		return X2_HTTP_RX_MORE;
	case X2_HTTP_HEAD_BAD:
		return rx_fail(rx, "unreadable response");
	case X2_HTTP_HEAD_DONE:
		break;
	}
	rx->head_done = TRUE;
	st = rx_got_head(rx);
	if (st != X2_HTTP_RX_MORE)
		return st;
	left = rx->raw->len - rx->head.head_len;
	if (left == 0)
		return X2_HTTP_RX_MORE;
	/* body bytes that came with the head */
	rest = g_malloc(left);
	memcpy(rest, rx->raw->data + rx->head.head_len, left);
	g_byte_array_set_size(rx->raw, 0);
	st = rx_body(rx, rest, left);
	g_free(rest);
	return st;
}

X2HttpRxState
x2_http_rx_eof(X2HttpRx *rx)
{
	const X2HttpHead *h = &rx->head;

	g_return_val_if_fail(rx != NULL, X2_HTTP_RX_FAIL);
	if (!rx->head_done)
		return rx_fail(rx, "the server closed the connection without an answer");
	if (rx->body == NULL)
		return rx_fail(rx, "no body");
	if (h->chunked || (h->have_length && rx->body->len < h->length))
		return rx_fail(rx, "the body is incomplete");
	return X2_HTTP_RX_DONE;
}
