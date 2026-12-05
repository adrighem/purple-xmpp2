/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file http_get.c HTTP GET client pieces (pure logic), see http_get.h
 */
#include "http_get.h"

#include <string.h>

/* Interim responses tolerated before the final one */
#define MAX_INTERIM 4

/* Bytes of trailers tolerated after the last chunk */
#define MAX_TRAILER 8192

static gboolean
has_ctl(const char *s)
{
	for (; *s != '\0'; s++)
		if ((guchar)*s < 0x20 || *s == 0x7f)
			return TRUE;
	return FALSE;
}

void
x2_http_head_clear(X2HttpHead *head)
{
	if (head == NULL)
		return;
	g_free(head->type);
	g_free(head->location);
	memset(head, 0, sizeof(*head));
}

/* Strict decimal, no sign, no overflow; the whole of @a s */
static gboolean
parse_u64(const char *s, guint64 *out)
{
	guint64 v = 0;

	if (*s == '\0')
		return FALSE;
	for (; *s != '\0'; s++) {
		guint d;

		if (!g_ascii_isdigit(*s))
			return FALSE;
		d = (guint)(*s - '0');
		if (v > (G_MAXUINT64 - d) / 10)
			return FALSE;
		v = v * 10 + d;
	}
	*out = v;
	return TRUE;
}

/* "chunked" must be the only (or last) Transfer-Encoding token, and the
 * only one we understand: gzip and friends would need a decoder */
static gboolean
te_is_chunked(const char *value)
{
	return g_ascii_strcasecmp(value, "chunked") == 0;
}

/* One header line "Name: value" of the final response */
static gboolean
head_line(X2HttpHead *h, const char *name, const char *value,
          gboolean *seen_length)
{
	if (g_ascii_strcasecmp(name, "Content-Length") == 0) {
		guint64 v;

		/* a second one, even equal, is refused: do not guess */
		if (*seen_length || !parse_u64(value, &v))
			return FALSE;
		*seen_length = TRUE;
		h->have_length = TRUE;
		h->length = v;
	} else if (g_ascii_strcasecmp(name, "Transfer-Encoding") == 0) {
		if (!te_is_chunked(value))
			return FALSE;
		h->chunked = TRUE;
	} else if (g_ascii_strcasecmp(name, "Content-Encoding") == 0) {
		if (g_ascii_strcasecmp(value, "identity") != 0 && *value != '\0')
			h->encoded = TRUE;
	} else if (g_ascii_strcasecmp(name, "Content-Type") == 0) {
		const char *semi = strchr(value, ';');
		char *t = semi ? g_strndup(value, semi - value) : g_strdup(value);

		g_free(h->type);
		h->type = g_ascii_strdown(g_strstrip(t), -1);
		g_free(t);
	} else if (g_ascii_strcasecmp(name, "Location") == 0) {
		g_free(h->location);
		h->location = g_strdup(value);
	}
	return TRUE;
}

/* Parses one head: buf[0..end) is status line and headers, no blank line */
static gboolean
parse_one_head(const char *buf, gsize end, X2HttpHead *h)
{
	char *text = g_strndup(buf, end);
	char **lines = g_strsplit(text, "\r\n", -1);
	gboolean seen_length = FALSE, ok = TRUE;
	guint i;

	g_free(text);
	if (lines[0] == NULL || !x2_upload_status_parse(lines[0], &h->status))
		ok = FALSE;
	for (i = 1; ok && lines[i] != NULL; i++) {
		char *colon = strchr(lines[i], ':');
		char *name, *value;

		/* no obs-fold, no bare LF or CR inside a line */
		if (colon == NULL || colon == lines[i] || has_ctl(lines[i]) ||
		    lines[i][0] == ' ' || lines[i][0] == '\t') {
			ok = FALSE;
			break;
		}
		name = g_strndup(lines[i], colon - lines[i]);
		value = g_strstrip(g_strdup(colon + 1));
		if (strpbrk(name, " \t") != NULL)
			ok = FALSE;
		else
			ok = head_line(h, name, value, &seen_length);
		g_free(name);
		g_free(value);
	}
	if (ok && h->chunked && h->have_length)
		ok = FALSE;
	g_strfreev(lines);
	return ok;
}

/* Offset of the "\r\n\r\n" at or after @a from, or -1 */
static gssize
find_blank(const char *buf, gsize len, gsize from)
{
	gsize i;

	for (i = from; i + 3 < len; i++)
		if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
		    buf[i + 3] == '\n')
			return (gssize)i;
	return -1;
}

X2HttpHeadState
x2_http_head_parse(const char *buf, gsize len, X2HttpHead *head)
{
	gsize off = 0;
	guint interim = 0;

	g_return_val_if_fail(head != NULL, X2_HTTP_HEAD_BAD);
	memset(head, 0, sizeof(*head));

	for (;;) {
		gssize end = find_blank(buf, len, off);

		if (end < 0) {
			/* an interim head parsed earlier must not leak: the caller
			 * feeds the whole buffer again and the entry memset would
			 * forget the strings */
			x2_http_head_clear(head);
			return len - off > X2_HTTP_HEAD_MAX ? X2_HTTP_HEAD_BAD
			                                    : X2_HTTP_HEAD_MORE;
		}
		x2_http_head_clear(head);
		/* a NUL would end the head early in the C string code below */
		if ((gsize)end - off > X2_HTTP_HEAD_MAX ||
		    memchr(buf + off, '\0', (gsize)end - off) != NULL ||
		    !parse_one_head(buf + off, (gsize)end - off, head)) {
			x2_http_head_clear(head);
			return X2_HTTP_HEAD_BAD;
		}
		off = (gsize)end + 4;
		if (head->status >= 100 && head->status < 200 &&
		    head->status != 101) {
			if (++interim > MAX_INTERIM) {
				x2_http_head_clear(head);
				return X2_HTTP_HEAD_BAD;
			}
			continue;
		}
		head->head_len = off;
		return X2_HTTP_HEAD_DONE;
	}
}

char *
x2_http_get_request(const X2UploadUrl *url, const char *user_agent,
                    const char *accept)
{
	GString *s;

	g_return_val_if_fail(url != NULL && url->host != NULL && url->path != NULL,
	                     NULL);
	s = g_string_new(NULL);
	g_string_append_printf(s, "GET %s HTTP/1.1\r\n", url->path);
	if (url->port == (url->https ? 443 : 80))
		g_string_append_printf(s, "Host: %s\r\n", url->host);
	else
		g_string_append_printf(s, "Host: %s:%d\r\n", url->host, url->port);
	if (user_agent != NULL && !has_ctl(user_agent))
		g_string_append_printf(s, "User-Agent: %s\r\n", user_agent);
	if (accept != NULL && !has_ctl(accept))
		g_string_append_printf(s, "Accept: %s\r\n", accept);
	g_string_append(s, "Accept-Encoding: identity\r\n"
	                   "Connection: close\r\n\r\n");
	return g_string_free(s, FALSE);
}

char *
x2_http_resolve_location(const X2UploadUrl *base, const char *location)
{
	char *loc, *out = NULL;

	g_return_val_if_fail(base != NULL, NULL);
	if (location == NULL)
		return NULL;
	loc = g_strstrip(g_strdup(location));
	if (*loc == '\0' || has_ctl(loc) || strchr(loc, ' ') != NULL) {
		g_free(loc);
		return NULL;
	}
	if (g_ascii_strncasecmp(loc, "https://", 8) == 0 ||
	    g_ascii_strncasecmp(loc, "http://", 7) == 0) {
		return loc;
	}
	if (loc[0] == '/' && loc[1] != '/') {
		char *frag = strchr(loc, '#');

		if (frag != NULL)
			*frag = '\0';
		if (base->port == (base->https ? 443 : 80))
			out = g_strdup_printf("%s://%s%s", base->https ? "https" : "http",
			                      base->host, loc);
		else
			out = g_strdup_printf("%s://%s:%d%s",
			                      base->https ? "https" : "http", base->host,
			                      base->port, loc);
	}
	g_free(loc);
	return out;
}

gboolean
x2_http_redirect_target(const X2UploadUrl *base, const char *location,
                        gboolean allow_http, gboolean allow_local,
                        X2UploadUrl *out)
{
	char *next = x2_http_resolve_location(base, location);
	gboolean ok = next != NULL && x2_upload_url_parse(next, out, NULL);

	g_free(next);
	if (ok && !out->https && !allow_http)
		ok = FALSE;
	/* a redirect must not aim the request at the user's own network */
	if (ok && !allow_local && x2_upload_host_is_local(out->host))
		ok = FALSE;
	/* no port hopping: the default port of the scheme, or the port the
	 * request already went to on the same host (no probing of odd ports) */
	if (ok && out->port != (out->https ? 443 : 80) &&
	    !(out->port == base->port &&
	      g_ascii_strcasecmp(out->host, base->host) == 0))
		ok = FALSE;
	if (!ok) {
		x2_upload_url_clear(out);
		memset(out, 0, sizeof(*out));
	}
	return ok;
}

enum {
	CH_SIZE,       /* reading the chunk size line */
	CH_DATA,       /* chunk data */
	CH_DATA_CR,    /* CR after chunk data */
	CH_DATA_LF,    /* LF after chunk data */
	CH_TRAILER,    /* trailer lines after the last chunk */
	CH_END
};

void
x2_http_chunked_init(X2HttpChunked *c)
{
	memset(c, 0, sizeof(*c));
	c->state = CH_SIZE;
}

/* Size line: hex digits, then optional ";extensions" (ignored) */
static gboolean
chunk_size(const X2HttpChunked *c, guint64 *size)
{
	guint64 v = 0;
	gsize i = 0;

	for (; i < c->line_len - 1 && g_ascii_isxdigit(c->line[i]); i++) {
		if (v > (G_MAXUINT64 >> 4))
			return FALSE;
		v = (v << 4) | (guint64)g_ascii_xdigit_value(c->line[i]);
	}
	if (i == 0 || (i < c->line_len - 1 && c->line[i] != ';' &&
	               c->line[i] != ' ' && c->line[i] != '\t'))
		return FALSE;
	*size = v;
	return TRUE;
}

/* A byte of the size line; DONE here means "line complete, size in *size" */
static X2HttpChunkState
size_byte(X2HttpChunked *c, guchar b, guint64 *size)
{
	if (b != '\n') {
		/* the CR is kept so that line_len tells a short line from none */
		if (c->line_len >= sizeof(c->line))
			return X2_HTTP_CHUNK_BAD;
		c->line[c->line_len++] = (char)b;
		return X2_HTTP_CHUNK_MORE;
	}
	if (c->line_len < 2 || c->line[c->line_len - 1] != '\r' ||
	    !chunk_size(c, size))
		return X2_HTTP_CHUNK_BAD;
	return X2_HTTP_CHUNK_DONE;
}

X2HttpChunkState
x2_http_chunked_feed(X2HttpChunked *c, const guchar *data, gsize len,
                     GByteArray *out, guint64 max_body)
{
	gsize i = 0;

	while (i < len) {
		switch (c->state) {
		case CH_SIZE: {
			guint64 size = 0;
			X2HttpChunkState r = size_byte(c, data[i++], &size);

			if (r == X2_HTTP_CHUNK_BAD)
				return r;
			if (r == X2_HTTP_CHUNK_DONE) {
				c->line_len = 0;
				if (size == 0) {
					c->state = CH_TRAILER;
					c->last = 0;
				} else if (size > max_body || out->len > max_body - size) {
					return X2_HTTP_CHUNK_TOO_BIG;
				} else {
					c->left = size;
					c->state = CH_DATA;
				}
			}
			break;
		}
		case CH_DATA: {
			gsize take = (gsize)MIN((guint64)(len - i), c->left);

			g_byte_array_append(out, data + i, (guint)take);
			i += take;
			c->left -= take;
			if (c->left == 0)
				c->state = CH_DATA_CR;
			break;
		}
		case CH_DATA_CR:
			if (data[i++] != '\r')
				return X2_HTTP_CHUNK_BAD;
			c->state = CH_DATA_LF;
			break;
		case CH_DATA_LF:
			if (data[i++] != '\n')
				return X2_HTTP_CHUNK_BAD;
			c->state = CH_SIZE;
			break;
		case CH_TRAILER: {
			/* lines up to an empty one; their content is not used */
			guchar b = data[i++];

			if (++c->trailer_bytes > MAX_TRAILER)
				return X2_HTTP_CHUNK_BAD;
			if (b == '\n') {
				if (c->last != '\r')
					return X2_HTTP_CHUNK_BAD;
				if (c->line_len == 1) {
					c->state = CH_END;
					return X2_HTTP_CHUNK_DONE;
				}
				c->line_len = 0;
			} else {
				c->line_len++;
			}
			c->last = b;
			break;
		}
		default:
			return X2_HTTP_CHUNK_DONE;
		}
	}
	return c->state == CH_END ? X2_HTTP_CHUNK_DONE : X2_HTTP_CHUNK_MORE;
}
