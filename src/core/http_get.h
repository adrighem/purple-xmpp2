/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file http_get.h HTTP GET client pieces (pure logic)
 *
 * What the small GET client of ext/httpget.c needs besides sockets: the
 * request head, the incremental parser of the response head (status, length,
 * type, redirect target, encodings), the decoder of a chunked body and the
 * resolution of a redirect target.  Only <glib.h> and core/upload_proto.h
 * (the URL parser, shared with the upload PUT) are used, so this file is unit
 * tested without libpurple's core.
 */
#ifndef XMPP2_CORE_HTTP_GET_H_
#define XMPP2_CORE_HTTP_GET_H_

#include <glib.h>

#include "upload_proto.h"

/** Largest response head we keep while waiting for the blank line. */
#define X2_HTTP_HEAD_MAX 16384

/** The parts of a response head that matter to the client. */
typedef struct {
	int status;
	gboolean have_length;
	guint64 length;       /* Content-Length, only if have_length */
	gboolean chunked;     /* Transfer-Encoding: chunked */
	gboolean encoded;     /* Content-Encoding other than identity */
	char *type;           /* lower case "type/subtype", no parameters, or NULL */
	char *location;       /* Location, trimmed, or NULL */
	gsize head_len;       /* bytes of the buffer the head (and 1xx) took */
} X2HttpHead;

typedef enum {
	X2_HTTP_HEAD_MORE,    /* the head is not complete, feed more */
	X2_HTTP_HEAD_DONE,    /* ::head is filled in */
	X2_HTTP_HEAD_BAD      /* not HTTP/1.x, a bad header, or too long */
} X2HttpHeadState;

/**
 * Parses the head at the start of @a buf (the bytes received so far).
 * Interim 1xx responses (except 101) are skipped, up to a few.  A repeated
 * or malformed Content-Length, a Content-Length together with chunked
 * encoding, a Transfer-Encoding other than chunked and a bare CR or LF in a
 * header are BAD (request smuggling style confusion).  Free the result with
 * x2_http_head_clear().
 */
X2HttpHeadState x2_http_head_parse(const char *buf, gsize len, X2HttpHead *head);
void x2_http_head_clear(X2HttpHead *head);

/**
 * Builds a GET request head for @a url: Host (with the port unless it is
 * the default), User-Agent, Accept, Accept-Encoding: identity and
 * Connection: close.  @a accept and @a user_agent may be NULL.
 *
 * @return A newly allocated string ending in CRLF CRLF.
 */
char *x2_http_get_request(const X2UploadUrl *url, const char *user_agent,
                          const char *accept);

/**
 * Resolves the Location of a redirect against the URL it came from.  Only an
 * absolute http(s) URL and an absolute path ("/x") are understood; anything
 * else, and anything with a control character or space, gives NULL.  The
 * caller still checks the scheme it allows.
 *
 * @return A newly allocated absolute URL, or NULL.
 */
char *x2_http_resolve_location(const X2UploadUrl *base, const char *location);

/**
 * The URL a redirect leads to: x2_http_resolve_location() and the URL
 * parser, plus the policy.  http is only followed (to) if @a allow_http, so
 * a redirect never downgrades an https fetch.  A target whose host is
 * local or private (x2_upload_host_is_local(): localhost, loopback,
 * private, link-local, CGNAT and unique-local addresses) is refused unless
 * @a allow_local (a test hook), so an image host cannot make us send a GET
 * into the user's network.  No port hopping: the target uses the default
 * port of its scheme, or the port of @a base if it is the same host.  Free
 * @a out with x2_upload_url_clear().
 *
 * @return TRUE and @a out, or FALSE (@a out is cleared).
 */
gboolean x2_http_redirect_target(const X2UploadUrl *base, const char *location,
                                 gboolean allow_http, gboolean allow_local,
                                 X2UploadUrl *out);

typedef enum {
	X2_HTTP_CHUNK_MORE,    /* feed more */
	X2_HTTP_CHUNK_DONE,    /* the last chunk and the trailers were read */
	X2_HTTP_CHUNK_BAD,     /* malformed */
	X2_HTTP_CHUNK_TOO_BIG  /* the body would exceed the limit */
} X2HttpChunkState;

/** Decoder of a chunked body: a few counters, no buffering of data. */
typedef struct {
	int state;
	guint64 left;      /* bytes of the current chunk still to come */
	char line[24];     /* chunk size line (without the CR) */
	gsize line_len;    /* bytes of the current line seen, CR included */
	guchar last;       /* previous byte of a line */
	guint trailer_bytes;
} X2HttpChunked;

void x2_http_chunked_init(X2HttpChunked *c);

/**
 * Feeds received bytes, appends the decoded body to @a out.  Fails with
 * TOO_BIG as soon as @a out would hold more than @a max_body bytes.  Bytes
 * after the end of the body are ignored.
 */
X2HttpChunkState x2_http_chunked_feed(X2HttpChunked *c, const guchar *data,
                                      gsize len, GByteArray *out,
                                      guint64 max_body);

#endif /* XMPP2_CORE_HTTP_GET_H_ */
