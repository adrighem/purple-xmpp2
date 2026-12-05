/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/http_get.c: response head parser (status, lengths,
 * types, smuggling guards), request head, redirect targets, chunked body
 * decoder with the size cap. */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "http_get.h"
#include "http_rx.h"

#define CRLF "\r\n"

static X2HttpHeadState
parse(const char *s, X2HttpHead *h)
{
	return x2_http_head_parse(s, strlen(s), h);
}

static void
test_head_ok(void)
{
	X2HttpHead h;
	const char *r = "HTTP/1.1 200 OK" CRLF "Content-Type: Image/PNG; x=1" CRLF
	                "Content-Length: 1234" CRLF CRLF "BODY";

	g_assert_cmpint(parse(r, &h), ==, X2_HTTP_HEAD_DONE);
	g_assert_cmpint(h.status, ==, 200);
	g_assert_true(h.have_length);
	g_assert_cmpuint(h.length, ==, 1234);
	g_assert_cmpstr(h.type, ==, "image/png");
	g_assert_false(h.chunked);
	g_assert_false(h.encoded);
	g_assert_cmpuint(h.head_len, ==, strlen(r) - 4);
	x2_http_head_clear(&h);
}

static void
test_head_incremental(void)
{
	const char *r = "HTTP/1.1 200 OK" CRLF "Content-Length: 5" CRLF CRLF;
	gsize i, n = strlen(r);

	for (i = 0; i < n; i++) {
		X2HttpHead h;

		g_assert_cmpint(x2_http_head_parse(r, i, &h), ==, X2_HTTP_HEAD_MORE);
	}
}

static void
test_head_interim_skipped(void)
{
	X2HttpHead h;
	const char *r = "HTTP/1.1 100 Continue" CRLF CRLF
	                "HTTP/1.1 200 OK" CRLF "Content-Length: 1" CRLF CRLF "x";

	g_assert_cmpint(parse(r, &h), ==, X2_HTTP_HEAD_DONE);
	g_assert_cmpint(h.status, ==, 200);
	g_assert_cmpuint(h.head_len, ==, strlen(r) - 1);
	x2_http_head_clear(&h);
}

/* The head is parsed again from the start on every feed.  An interim head
 * with strings (type, location) must not stay behind in the caller's head
 * when the final head is still incomplete: one copy per feed adds up to
 * hundreds of MB for a head fed byte by byte.  ASan/LSan sees the leak, the
 * asserts the stale state. */
static void
test_head_interim_then_split(void)
{
	GString *loc = g_string_new(NULL);
	char *wire;
	gsize i, n;
	X2HttpHead h;

	g_string_append_len(loc, "https://h.example/", 18);
	for (i = 0; i < 4000; i++)
		g_string_append_c(loc, 'a');
	wire = g_strdup_printf("HTTP/1.1 102 Processing" CRLF
	                       "Content-Type: image/png" CRLF "Location: %s" CRLF CRLF
	                       "HTTP/1.1 200 OK" CRLF "Content-Length: 1" CRLF CRLF,
	                       loc->str);
	n = strlen(wire);
	memset(&h, 0, sizeof(h));
	for (i = 0; i + 1 < n; i++) {
		X2HttpHeadState st = x2_http_head_parse(wire, i, &h);

		if (st == X2_HTTP_HEAD_DONE)
			break;
		g_assert_cmpint(st, ==, X2_HTTP_HEAD_MORE);
		g_assert_null(h.type);
		g_assert_null(h.location);
	}
	g_assert_cmpint(x2_http_head_parse(wire, n, &h), ==, X2_HTTP_HEAD_DONE);
	g_assert_cmpint(h.status, ==, 200);
	x2_http_head_clear(&h);
	g_free(wire);
	g_string_free(loc, TRUE);
}

static void
test_head_nul_refused(void)
{
	X2HttpHead h;
	const char r[] = "HTTP/1.1 200 OK" CRLF "X-A: a\0b" CRLF
	                 "Content-Length: 5" CRLF CRLF;
	const char r2[] = "HTTP/1.1 200 OK" CRLF "Content-Length: 5" CRLF
	                  "Location: /a\0.png" CRLF CRLF;

	g_assert_cmpint(x2_http_head_parse(r, sizeof(r) - 1, &h), ==,
	                X2_HTTP_HEAD_BAD);
	g_assert_cmpint(x2_http_head_parse(r2, sizeof(r2) - 1, &h), ==,
	                X2_HTTP_HEAD_BAD);
}

static void
test_head_too_many_interim(void)
{
	X2HttpHead h;
	GString *s = g_string_new(NULL);
	int i;

	for (i = 0; i < 6; i++)
		g_string_append(s, "HTTP/1.1 102 Processing" CRLF CRLF);
	g_string_append(s, "HTTP/1.1 200 OK" CRLF CRLF);
	g_assert_cmpint(x2_http_head_parse(s->str, s->len, &h), ==,
	                X2_HTTP_HEAD_BAD);
	g_string_free(s, TRUE);
}

static void
test_head_bad(void)
{
	static const char *const bad[] = {
		"garbage" CRLF CRLF,
		"HTTP/2 200 OK" CRLF CRLF,
		"HTTP/1.1 20 OK" CRLF CRLF,
		/* duplicate Content-Length, even equal */
		"HTTP/1.1 200 OK" CRLF "Content-Length: 5" CRLF
		"Content-Length: 5" CRLF CRLF,
		/* not a number, signed, overflow, empty */
		"HTTP/1.1 200 OK" CRLF "Content-Length: 5x" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "Content-Length: -1" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "Content-Length: 99999999999999999999" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "Content-Length:" CRLF CRLF,
		/* chunked and a length at once */
		"HTTP/1.1 200 OK" CRLF "Transfer-Encoding: chunked" CRLF
		"Content-Length: 5" CRLF CRLF,
		/* an encoding we cannot decode */
		"HTTP/1.1 200 OK" CRLF "Transfer-Encoding: gzip, chunked" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "Transfer-Encoding: gzip" CRLF CRLF,
		/* header without a colon, folded header, space in the name */
		"HTTP/1.1 200 OK" CRLF "NoColon" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "A: b" CRLF " folded" CRLF CRLF,
		"HTTP/1.1 200 OK" CRLF "Bad Name: x" CRLF CRLF,
		/* a bare LF inside a header line */
		"HTTP/1.1 200 OK" CRLF "A: b\nC: d" CRLF CRLF,
		NULL
	};
	int i;

	for (i = 0; bad[i] != NULL; i++) {
		X2HttpHead h;

		g_assert_cmpint(parse(bad[i], &h), ==, X2_HTTP_HEAD_BAD);
	}
}

static void
test_head_too_long(void)
{
	X2HttpHead h;
	GString *s = g_string_new("HTTP/1.1 200 OK" CRLF "X: ");

	g_string_append_len(s, "a", 1);
	while (s->len < X2_HTTP_HEAD_MAX + 100)
		g_string_append_c(s, 'a');
	/* no blank line yet and already over the limit */
	g_assert_cmpint(x2_http_head_parse(s->str, s->len, &h), ==,
	                X2_HTTP_HEAD_BAD);
	g_string_free(s, TRUE);
}

static void
test_head_encodings(void)
{
	X2HttpHead h;

	g_assert_cmpint(parse("HTTP/1.1 200 OK" CRLF "Content-Encoding: gzip" CRLF
	                      CRLF, &h), ==, X2_HTTP_HEAD_DONE);
	g_assert_true(h.encoded);
	x2_http_head_clear(&h);
	g_assert_cmpint(parse("HTTP/1.1 200 OK" CRLF "content-encoding: identity"
	                      CRLF "TRANSFER-ENCODING: Chunked" CRLF CRLF, &h), ==,
	                X2_HTTP_HEAD_DONE);
	g_assert_false(h.encoded);
	g_assert_true(h.chunked);
	x2_http_head_clear(&h);
}

static void
test_head_location(void)
{
	X2HttpHead h;

	g_assert_cmpint(parse("HTTP/1.1 302 Found" CRLF
	                      "Location:   https://x.example/a.png  " CRLF CRLF,
	                      &h), ==, X2_HTTP_HEAD_DONE);
	g_assert_cmpint(h.status, ==, 302);
	g_assert_cmpstr(h.location, ==, "https://x.example/a.png");
	x2_http_head_clear(&h);
}

static void
test_request(void)
{
	X2UploadUrl u;
	char *r;

	g_assert_true(x2_upload_url_parse("https://files.example/up/a.png?x=1#f",
	                                  &u, NULL));
	r = x2_http_get_request(&u, "ua/1", "image/*");
	g_assert_cmpstr(r, ==, "GET /up/a.png?x=1 HTTP/1.1\r\n"
	                       "Host: files.example\r\nUser-Agent: ua/1\r\n"
	                       "Accept: image/*\r\nAccept-Encoding: identity\r\n"
	                       "Connection: close\r\n\r\n");
	g_free(r);
	x2_upload_url_clear(&u);

	g_assert_true(x2_upload_url_parse("http://h:8080/a.png", &u, NULL));
	r = x2_http_get_request(&u, NULL, NULL);
	g_assert_nonnull(strstr(r, "Host: h:8080\r\n"));
	g_assert_null(strstr(r, "User-Agent"));
	g_free(r);
	x2_upload_url_clear(&u);

	/* a control character in a caller string never reaches the wire */
	g_assert_true(x2_upload_url_parse("https://h/a.png", &u, NULL));
	r = x2_http_get_request(&u, "ua\r\nX: y", "image/*");
	g_assert_null(strstr(r, "X: y"));
	g_free(r);
	x2_upload_url_clear(&u);
}

static void
test_resolve_location(void)
{
	X2UploadUrl u;
	char *r;

	g_assert_true(x2_upload_url_parse("https://a.example:8443/x/y.png", &u,
	                                  NULL));
	r = x2_http_resolve_location(&u, "https://b.example/z.png");
	g_assert_cmpstr(r, ==, "https://b.example/z.png");
	g_free(r);
	r = x2_http_resolve_location(&u, "/other/z.png?q=1#frag");
	g_assert_cmpstr(r, ==, "https://a.example:8443/other/z.png?q=1");
	g_free(r);
	/* relative, protocol-relative, other schemes, junk: not understood */
	g_assert_null(x2_http_resolve_location(&u, "z.png"));
	g_assert_null(x2_http_resolve_location(&u, "//evil.example/z.png"));
	g_assert_null(x2_http_resolve_location(&u, "ftp://evil.example/z.png"));
	g_assert_null(x2_http_resolve_location(&u, "javascript:alert(1)"));
	g_assert_null(x2_http_resolve_location(&u, ""));
	g_assert_null(x2_http_resolve_location(&u, NULL));
	g_assert_null(x2_http_resolve_location(&u, "https://b.example/a b.png"));
	g_assert_null(x2_http_resolve_location(&u, "/a\r\nX: y"));
	x2_upload_url_clear(&u);

	g_assert_true(x2_upload_url_parse("http://plain.example/p.png", &u, NULL));
	r = x2_http_resolve_location(&u, "/q.png");
	g_assert_cmpstr(r, ==, "http://plain.example/q.png");
	g_free(r);
	x2_upload_url_clear(&u);
}

static void
test_redirect_target(void)
{
	X2UploadUrl base, out;

	g_assert_true(x2_upload_url_parse("https://a.example/x.png", &base, NULL));
	/* https to https, to another host, or by path */
	g_assert_true(x2_http_redirect_target(&base, "https://b.example/y.png",
	                                      FALSE, FALSE, &out));
	g_assert_cmpstr(out.host, ==, "b.example");
	x2_upload_url_clear(&out);
	g_assert_true(x2_http_redirect_target(&base, "/z.png", FALSE, FALSE, &out));
	g_assert_cmpstr(out.host, ==, "a.example");
	g_assert_true(out.https);
	x2_upload_url_clear(&out);
	/* never a downgrade unless plain http is allowed */
	g_assert_false(x2_http_redirect_target(&base, "http://b.example/y.png",
	                                       FALSE, FALSE, &out));
	g_assert_null(out.host);
	g_assert_true(x2_http_redirect_target(&base, "http://b.example/y.png",
	                                      TRUE, FALSE, &out));
	g_assert_false(out.https);
	x2_upload_url_clear(&out);
	/* a plain-http base with a relative target stays http (allowed) */
	x2_upload_url_clear(&base);
	g_assert_true(x2_upload_url_parse("http://a.example/x.png", &base, NULL));
	g_assert_false(x2_http_redirect_target(&base, "/z.png", FALSE, FALSE, &out));
	g_assert_true(x2_http_redirect_target(&base, "/z.png", TRUE, FALSE, &out));
	x2_upload_url_clear(&out);
	/* junk */
	g_assert_false(x2_http_redirect_target(&base, "ftp://x/y.png", TRUE, FALSE, &out));
	g_assert_false(x2_http_redirect_target(&base, "https://u:p@x/y.png", TRUE, FALSE,
	                                       &out));
	g_assert_false(x2_http_redirect_target(&base, NULL, TRUE, FALSE, &out));
	x2_upload_url_clear(&base);
}

/* A redirect must not aim us at the user's network, and must not hop ports */
static void
test_redirect_local_and_ports(void)
{
	X2UploadUrl base, out;
	static const char *const bad[] = {
		"https://127.0.0.1/a.png", "https://127.1/a.png",
		"https://localhost/a.png", "https://x.localhost/a.png",
		"https://10.1.2.3/a.png", "https://192.168.0.1/a.png",
		"https://172.16.0.9/a.png", "https://169.254.169.254/a.png",
		"https://100.64.0.1/a.png", "https://0.0.0.0/a.png",
		"https://2130706433/a.png",
		/* a non-default port that is not the one we are on */
		"https://b.example:8443/a.png", "https://a.example:8443/a.png",
		NULL
	};
	int i;

	g_assert_true(x2_upload_url_parse("https://a.example/x.png", &base, NULL));
	for (i = 0; bad[i] != NULL; i++) {
		g_assert_false(x2_http_redirect_target(&base, bad[i], TRUE, FALSE, &out));
		g_assert_null(out.host);
	}
	/* a local target is followed when the test hook says so */
	g_assert_true(x2_http_redirect_target(&base, "https://127.0.0.1/a.png",
	                                      FALSE, TRUE, &out));
	x2_upload_url_clear(&out);
	/* public IP literals, 172.32 and 100.128 are not private */
	g_assert_true(x2_http_redirect_target(&base, "https://93.184.216.34/a.png",
	                                      FALSE, FALSE, &out));
	x2_upload_url_clear(&out);
	g_assert_true(x2_http_redirect_target(&base, "https://172.32.0.1/a.png",
	                                      FALSE, FALSE, &out));
	x2_upload_url_clear(&out);
	x2_upload_url_clear(&base);

	/* the same host keeps its non-default port, relative targets too */
	g_assert_true(x2_upload_url_parse("https://a.example:8443/x.png", &base,
	                                  NULL));
	g_assert_true(x2_http_redirect_target(&base, "/y.png", FALSE, FALSE, &out));
	g_assert_cmpint(out.port, ==, 8443);
	x2_upload_url_clear(&out);
	g_assert_true(x2_http_redirect_target(&base, "https://A.example:8443/y.png",
	                                      FALSE, FALSE, &out));
	x2_upload_url_clear(&out);
	g_assert_false(x2_http_redirect_target(&base, "https://a.example:9443/y.png",
	                                       FALSE, FALSE, &out));
	g_assert_false(x2_http_redirect_target(&base, "https://b.example:8443/y.png",
	                                       FALSE, FALSE, &out));
	/* the default port is fine, for any host */
	g_assert_true(x2_http_redirect_target(&base, "https://b.example/y.png",
	                                      FALSE, FALSE, &out));
	x2_upload_url_clear(&out);
	x2_upload_url_clear(&base);
}

/* ---- chunked ---- */

static X2HttpChunkState
chunked_all(const char *wire, gsize step, guint64 max, GByteArray *out)
{
	X2HttpChunked c;
	gsize n = strlen(wire), i;
	X2HttpChunkState st = X2_HTTP_CHUNK_MORE;

	x2_http_chunked_init(&c);
	for (i = 0; i < n; i += step) {
		st = x2_http_chunked_feed(&c, (const guchar *)wire + i,
		                          MIN(step, n - i), out, max);
		if (st != X2_HTTP_CHUNK_MORE)
			return st;
	}
	return st;
}

static void
test_chunked_ok_any_split(void)
{
	const char *wire = "5" CRLF "hello" CRLF "6;ext=1" CRLF " world" CRLF
	                   "0" CRLF "Trailer: x" CRLF CRLF;
	gsize step;

	for (step = 1; step <= strlen(wire); step++) {
		GByteArray *out = g_byte_array_new();

		g_assert_cmpint(chunked_all(wire, step, 100, out), ==,
		                X2_HTTP_CHUNK_DONE);
		g_assert_cmpuint(out->len, ==, 11);
		g_assert_cmpint(memcmp(out->data, "hello world", 11), ==, 0);
		g_byte_array_free(out, TRUE);
	}
}

static void
test_chunked_hex_and_empty(void)
{
	GByteArray *out = g_byte_array_new();

	g_assert_cmpint(chunked_all("A" CRLF "0123456789" CRLF "0" CRLF CRLF, 4,
	                            100, out), ==, X2_HTTP_CHUNK_DONE);
	g_assert_cmpuint(out->len, ==, 10);
	g_byte_array_set_size(out, 0);
	g_assert_cmpint(chunked_all("0" CRLF CRLF, 1, 100, out), ==,
	                X2_HTTP_CHUNK_DONE);
	g_assert_cmpuint(out->len, ==, 0);
	g_byte_array_free(out, TRUE);
}

static void
test_chunked_cap(void)
{
	GByteArray *out = g_byte_array_new();

	/* a declared chunk over the cap fails before its data arrives */
	g_assert_cmpint(chunked_all("100" CRLF, 1, 100, out), ==,
	                X2_HTTP_CHUNK_TOO_BIG);
	g_byte_array_set_size(out, 0);
	/* the sum of chunks over the cap */
	g_assert_cmpint(chunked_all("3" CRLF "abc" CRLF "3" CRLF "def" CRLF
	                            "0" CRLF CRLF, 2, 5, out), ==,
	                X2_HTTP_CHUNK_TOO_BIG);
	g_assert_cmpuint(out->len, <=, 5);
	g_byte_array_set_size(out, 0);
	/* exactly the cap is fine */
	g_assert_cmpint(chunked_all("3" CRLF "abc" CRLF "2" CRLF "de" CRLF
	                            "0" CRLF CRLF, 2, 5, out), ==,
	                X2_HTTP_CHUNK_DONE);
	/* a huge size does not overflow */
	g_byte_array_set_size(out, 0);
	g_assert_cmpint(chunked_all("ffffffffffffffff" CRLF, 3, 100, out), ==,
	                X2_HTTP_CHUNK_TOO_BIG);
	g_assert_cmpint(chunked_all("fffffffffffffffff" CRLF, 3, 100, out), ==,
	                X2_HTTP_CHUNK_BAD);
	g_byte_array_free(out, TRUE);
}

static void
test_chunked_malformed(void)
{
	static const char *const bad[] = {
		"zz" CRLF,                             /* not hex */
		CRLF,                                  /* no size */
		"5\nhello",                            /* bare LF */
		"5" CRLF "helloXY",                    /* no CRLF after data */
		"5" CRLF "hello\r\n-" CRLF,            /* garbage size */
		"1;" "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" CRLF, /* line too long */
		"0" CRLF "Trailer: x\n\n",             /* bare LF in trailer */
		NULL
	};
	int i;

	for (i = 0; bad[i] != NULL; i++) {
		GByteArray *out = g_byte_array_new();

		g_assert_cmpint(chunked_all(bad[i], 1, 100, out), ==,
		                X2_HTTP_CHUNK_BAD);
		g_byte_array_free(out, TRUE);
	}
}

static void
test_chunked_trailer_limit(void)
{
	X2HttpChunked c;
	GByteArray *out = g_byte_array_new();
	X2HttpChunkState st;
	guchar line[256];
	int i;

	x2_http_chunked_init(&c);
	st = x2_http_chunked_feed(&c, (const guchar *)"0" CRLF, 3, out, 10);
	g_assert_cmpint(st, ==, X2_HTTP_CHUNK_MORE);
	memset(line, 'a', sizeof(line) - 2);
	line[sizeof(line) - 2] = '\r';
	line[sizeof(line) - 1] = '\n';
	for (i = 0; i < 100 && st == X2_HTTP_CHUNK_MORE; i++)
		st = x2_http_chunked_feed(&c, line, sizeof(line), out, 10);
	g_assert_cmpint(st, ==, X2_HTTP_CHUNK_BAD);
	g_byte_array_free(out, TRUE);
}

/* ---- the response receiver ---- */

static gboolean
png_only(const char *t)
{
	return g_strcmp0(t, "image/png") == 0 || t == NULL;
}

static X2HttpRx *
rx_new(const char *url, gboolean allow_http, guint64 max_body,
       gboolean (*type_ok)(const char *))
{
	X2UploadUrl u;
	X2HttpRxOpts o = { 0 };
	X2HttpRx *rx;

	g_assert_true(x2_upload_url_parse(url, &u, NULL));
	o.allow_http = allow_http;
	o.max_body = max_body;
	o.type_ok = type_ok;
	rx = x2_http_rx_new(&u, &o);
	x2_upload_url_clear(&u);
	return rx;
}

/* Feeds @a wire in pieces of @a step bytes; the state of the last feed, or
 * of the first that is not MORE */
static X2HttpRxState
rx_feed(X2HttpRx *rx, const char *wire, gsize step)
{
	gsize n = strlen(wire), i;
	X2HttpRxState st = X2_HTTP_RX_MORE;

	for (i = 0; i < n && st == X2_HTTP_RX_MORE; i += step)
		st = x2_http_rx_feed(rx, (const guchar *)wire + i, MIN(step, n - i));
	return st;
}

static void
expect_body(X2HttpRx *rx, const char *body)
{
	GByteArray *b = x2_http_rx_take_body(rx);

	g_assert_nonnull(b);
	g_assert_cmpuint(b->len, ==, strlen(body));
	if (b->len > 0)
		g_assert_cmpint(memcmp(b->data, body, b->len), ==, 0);
	g_byte_array_free(b, TRUE);
}

static void
test_rx_length_any_split(void)
{
	const char *wire = "HTTP/1.1 200 OK" CRLF "Content-Type: image/png" CRLF
	                   "Content-Length: 5" CRLF CRLF "hello";
	gsize step;

	for (step = 1; step <= strlen(wire); step++) {
		X2HttpRx *rx = rx_new("https://h.example/a.png", FALSE, 100, png_only);

		g_assert_cmpint(rx_feed(rx, wire, step), ==, X2_HTTP_RX_DONE);
		expect_body(rx, "hello");
		x2_http_rx_free(rx);
	}
}

static void
test_rx_chunked_and_eof(void)
{
	X2HttpRx *rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);

	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF
	                        "Transfer-Encoding: chunked" CRLF CRLF
	                        "3" CRLF "abc" CRLF "2" CRLF "de" CRLF "0" CRLF CRLF,
	                        3), ==, X2_HTTP_RX_DONE);
	expect_body(rx, "abcde");
	x2_http_rx_free(rx);

	/* no length: the end of the connection ends the body */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF CRLF "all of it", 4),
	                ==, X2_HTTP_RX_MORE);
	g_assert_cmpint(x2_http_rx_eof(rx), ==, X2_HTTP_RX_DONE);
	expect_body(rx, "all of it");
	x2_http_rx_free(rx);

	/* an empty body */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 0"
	                        CRLF CRLF, 100), ==, X2_HTTP_RX_DONE);
	expect_body(rx, "");
	x2_http_rx_free(rx);

	/* bytes after Content-Length are ignored */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 2"
	                        CRLF CRLF "okEXTRA", 100), ==, X2_HTTP_RX_DONE);
	expect_body(rx, "ok");
	x2_http_rx_free(rx);
}

static void
test_rx_truncated(void)
{
	X2HttpRx *rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);

	/* closed before an answer */
	g_assert_cmpint(x2_http_rx_eof(rx), ==, X2_HTTP_RX_FAIL);
	g_assert_nonnull(x2_http_rx_error(rx));
	x2_http_rx_free(rx);
	/* closed in the head */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Cont", 100), ==,
	                X2_HTTP_RX_MORE);
	g_assert_cmpint(x2_http_rx_eof(rx), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	/* shorter than Content-Length */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 9"
	                        CRLF CRLF "short", 100), ==, X2_HTTP_RX_MORE);
	g_assert_cmpint(x2_http_rx_eof(rx), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	/* chunked without the last chunk */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF
	                        "Transfer-Encoding: chunked" CRLF CRLF
	                        "3" CRLF "abc" CRLF, 100), ==, X2_HTTP_RX_MORE);
	g_assert_cmpint(x2_http_rx_eof(rx), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
}

static void
test_rx_refusals(void)
{
	X2HttpRx *rx;

	/* status other than 200: no body is read */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 404 Not Found" CRLF
	                        "Content-Length: 3" CRLF CRLF "abc", 100), ==,
	                X2_HTTP_RX_FAIL);
	g_assert_cmpstr(x2_http_rx_error(rx), ==, "HTTP status 404");
	x2_http_rx_free(rx);

	/* a Content-Length over the cap fails with the head alone */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 101"
	                        CRLF CRLF, 100), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 100"
	                        CRLF CRLF, 100), ==, X2_HTTP_RX_MORE);
	x2_http_rx_free(rx);

	/* the cap without a length, and with chunks */
	rx = rx_new("https://h.example/a.png", FALSE, 4, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF CRLF "12345", 2), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	rx = rx_new("https://h.example/a.png", FALSE, 4, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF
	                        "Transfer-Encoding: chunked" CRLF CRLF
	                        "5" CRLF "12345" CRLF "0" CRLF CRLF, 100), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);

	/* an encoding we cannot decode */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF
	                        "Content-Encoding: gzip" CRLF CRLF "x", 100), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);

	/* an unreadable head */
	rx = rx_new("https://h.example/a.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "junk" CRLF CRLF, 100), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
}

static void
test_rx_type(void)
{
	X2HttpRx *rx;

	rx = rx_new("https://h.example/a.png", FALSE, 100, png_only);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF
	                        "Content-Type: text/html; charset=utf-8" CRLF
	                        "Content-Length: 3" CRLF CRLF "abc", 100), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	/* no Content-Type reaches the callback as NULL */
	rx = rx_new("https://h.example/a.png", FALSE, 100, png_only);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 3"
	                        CRLF CRLF "abc", 100), ==, X2_HTTP_RX_DONE);
	x2_http_rx_free(rx);
}

static void
test_rx_redirects(void)
{
	X2HttpRx *rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	const X2UploadUrl *t;

	/* to another host, then on to an absolute path of that host */
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
	                        "Location: https://b.example/y.png" CRLF
	                        "Content-Length: 0" CRLF CRLF, 100), ==,
	                X2_HTTP_RX_REDIRECT);
	t = x2_http_rx_target(rx);
	g_assert_cmpstr(t->host, ==, "b.example");
	g_assert_cmpint(t->port, ==, 443);
	g_assert_cmpstr(x2_http_rx_url(rx)->host, ==, "a.example");
	x2_http_rx_follow(rx);
	g_assert_cmpstr(x2_http_rx_url(rx)->host, ==, "b.example");
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 307 Temporary Redirect" CRLF
	                        "Location: /z.png" CRLF CRLF, 100), ==,
	                X2_HTTP_RX_REDIRECT);
	g_assert_cmpstr(x2_http_rx_target(rx)->path, ==, "/z.png");
	g_assert_cmpint(x2_http_rx_target(rx)->port, ==, 443);
	x2_http_rx_follow(rx);
	/* the answer to the last request */
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 200 OK" CRLF "Content-Length: 2"
	                        CRLF CRLF "ok", 100), ==, X2_HTTP_RX_DONE);
	expect_body(rx, "ok");
	x2_http_rx_free(rx);
}

static void
test_rx_redirect_policy(void)
{
	X2HttpRx *rx;
	int i;

	/* never a downgrade to http... */
	rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 301 Moved" CRLF
	                        "Location: http://a.example/x.png" CRLF CRLF, 100),
	                ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	/* ...unless plain http is allowed */
	rx = rx_new("https://a.example/x.png", TRUE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 301 Moved" CRLF
	                        "Location: http://a.example/x.png" CRLF CRLF, 100),
	                ==, X2_HTTP_RX_REDIRECT);
	g_assert_false(x2_http_rx_target(rx)->https);
	x2_http_rx_free(rx);
	/* no Location, a Location that is not understood */
	rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF CRLF, 100), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
	                        "Location: ftp://a.example/x.png" CRLF CRLF, 100),
	                ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	/* 300 is not a redirect we follow */
	rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 300 Multiple" CRLF
	                        "Location: https://b.example/x.png" CRLF CRLF, 100),
	                ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);

	/* never into the user's network, not even by absolute URL */
	rx = rx_new("https://a.example/x.png", TRUE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
	                        "Location: https://192.168.1.1/x.png" CRLF CRLF,
	                        100), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
	rx = rx_new("https://a.example/x.png", TRUE, 100, NULL);
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
	                        "Location: http://localhost:8080/x.png" CRLF CRLF,
	                        100), ==, X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);

	/* a loop ends after three redirects */
	rx = rx_new("https://a.example/x.png", FALSE, 100, NULL);
	for (i = 0; i < 3; i++) {
		g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
		                        "Location: /again.png" CRLF CRLF, 100), ==,
		                X2_HTTP_RX_REDIRECT);
		x2_http_rx_follow(rx);
	}
	g_assert_cmpint(rx_feed(rx, "HTTP/1.1 302 Found" CRLF
	                        "Location: /again.png" CRLF CRLF, 100), ==,
	                X2_HTTP_RX_FAIL);
	x2_http_rx_free(rx);
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/http_get/head/ok", test_head_ok);
	g_test_add_func("/http_get/head/incremental", test_head_incremental);
	g_test_add_func("/http_get/head/interim", test_head_interim_skipped);
	g_test_add_func("/http_get/head/interim-then-split",
	                test_head_interim_then_split);
	g_test_add_func("/http_get/head/nul", test_head_nul_refused);
	g_test_add_func("/http_get/head/too-many-interim",
	                test_head_too_many_interim);
	g_test_add_func("/http_get/head/bad", test_head_bad);
	g_test_add_func("/http_get/head/too-long", test_head_too_long);
	g_test_add_func("/http_get/head/encodings", test_head_encodings);
	g_test_add_func("/http_get/head/location", test_head_location);
	g_test_add_func("/http_get/request", test_request);
	g_test_add_func("/http_get/resolve-location", test_resolve_location);
	g_test_add_func("/http_get/redirect-target", test_redirect_target);
	g_test_add_func("/http_get/redirect-local-ports",
	                test_redirect_local_and_ports);
	g_test_add_func("/http_get/rx/length-any-split", test_rx_length_any_split);
	g_test_add_func("/http_get/rx/chunked-eof", test_rx_chunked_and_eof);
	g_test_add_func("/http_get/rx/truncated", test_rx_truncated);
	g_test_add_func("/http_get/rx/refusals", test_rx_refusals);
	g_test_add_func("/http_get/rx/type", test_rx_type);
	g_test_add_func("/http_get/rx/redirects", test_rx_redirects);
	g_test_add_func("/http_get/rx/redirect-policy", test_rx_redirect_policy);
	g_test_add_func("/http_get/chunked/any-split", test_chunked_ok_any_split);
	g_test_add_func("/http_get/chunked/hex-empty", test_chunked_hex_and_empty);
	g_test_add_func("/http_get/chunked/cap", test_chunked_cap);
	g_test_add_func("/http_get/chunked/malformed", test_chunked_malformed);
	g_test_add_func("/http_get/chunked/trailer-limit",
	                test_chunked_trailer_limit);
	return g_test_run();
}
