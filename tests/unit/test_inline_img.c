/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/inline_img.c: which messages are a shared image link,
 * acceptable content types, the size cap, and the magic-byte sniffing with
 * header sizes (PNG, JPEG, GIF, WebP) including hostile files. */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "inline_img.h"

#define U "https://upload.example/slot/0a1b2c/photo.png"

static void
cand(const char *body, const char *oob, gboolean http, const char *expect)
{
	char *r = x2_img_candidate(body, oob, http, FALSE);

	g_assert_cmpstr(r, ==, expect);
	g_free(r);
}

static void
test_candidate_basic(void)
{
	cand(U, NULL, FALSE, U);
	cand("  " U "\n", NULL, FALSE, U);
	cand(U, U, FALSE, U);
	cand(U, "  " U " ", FALSE, U);
	cand(NULL, U, FALSE, U);
	cand("", U, FALSE, U);
	cand("https://h.example/a.JPG", NULL, FALSE, "https://h.example/a.JPG");
	cand("https://h.example/a.jpeg?sig=1&x=2", NULL, FALSE,
	     "https://h.example/a.jpeg?sig=1&x=2");
	cand("https://h.example:8443/a.webp", NULL, FALSE,
	     "https://h.example:8443/a.webp");
	cand("https://h.example/a.gif", NULL, FALSE, "https://h.example/a.gif");
}

static void
test_candidate_rejected(void)
{
	/* text around the link, two links, more than one line */
	cand("look " U, NULL, FALSE, NULL);
	cand(U " nice", NULL, FALSE, NULL);
	cand(U " " U, NULL, FALSE, NULL);
	cand(U "\n" U, NULL, FALSE, NULL);
	cand(U "\nthanks", NULL, FALSE, NULL);
	/* the OOB url must be the body: no showing one link, fetching another */
	cand(U, "https://evil.example/x.png", FALSE, NULL);
	cand("see this", U, FALSE, NULL);
	/* nothing */
	cand(NULL, NULL, FALSE, NULL);
	cand("", NULL, FALSE, NULL);
	cand("   ", NULL, FALSE, NULL);
	cand("", "", FALSE, NULL);
}

/* A link to the user's own network is no candidate, whatever the sender says */
static void
test_candidate_local(void)
{
	static const char *const local[] = {
		"https://localhost/a.png", "https://127.0.0.1/a.png",
		"https://127.0.0.1:8443/a.png", "https://10.0.0.5/a.png",
		"https://192.168.1.1/a.png", "https://169.254.169.254/a.png",
		"https://LOCALHOST./a.png", "https://x.y.localhost/a.png", NULL
	};
	int i;

	for (i = 0; local[i] != NULL; i++) {
		char *r = x2_img_candidate(local[i], NULL, TRUE, FALSE);

		g_assert_null(r);
		/* also as the only OOB url */
		r = x2_img_candidate(NULL, local[i], TRUE, FALSE);
		g_assert_null(r);
		/* the test hook lets it through */
		r = x2_img_candidate(local[i], NULL, TRUE, TRUE);
		g_assert_nonnull(r);
		g_free(r);
	}
	cand("https://93.184.216.34/a.png", NULL, FALSE,
	     "https://93.184.216.34/a.png");
}

static void
test_candidate_scheme(void)
{
	/* http only when allowed */
	cand("http://h.example/a.png", NULL, FALSE, NULL);
	cand("http://h.example/a.png", NULL, TRUE, "http://h.example/a.png");
	cand("HTTPS://H.EXAMPLE/A.PNG", NULL, FALSE, "HTTPS://H.EXAMPLE/A.PNG");
	/* encrypted media is lurch's business, other schemes are never fetched */
	cand("aesgcm://h.example/a.png#0011223344556677", NULL, FALSE, NULL);
	cand("aesgcm://h.example/a.png#0011223344556677", NULL, TRUE, NULL);
	cand("ftp://h.example/a.png", NULL, TRUE, NULL);
	cand("file:///etc/passwd.png", NULL, TRUE, NULL);
	cand("xmpp:a@b.example?x.png", NULL, TRUE, NULL);
	cand("data:image/png;base64,AAAA", NULL, TRUE, NULL);
	cand("javascript:alert(1).png", NULL, TRUE, NULL);
	cand("//h.example/a.png", NULL, TRUE, NULL);
}

static void
test_candidate_extension(void)
{
	/* arbitrary links are never probed: an image extension is required */
	cand("https://news.example/story", NULL, FALSE, NULL);
	cand("https://news.example/story.html", NULL, FALSE, NULL);
	cand("https://news.example/png", NULL, FALSE, NULL);
	cand("https://news.example/a.png.html", NULL, FALSE, NULL);
	cand("https://news.example/.png", NULL, FALSE, NULL);
	cand("https://news.example/dl?file=a.png", NULL, FALSE, NULL);
	cand("https://news.example/a.svg", NULL, FALSE, NULL);
	cand("https://news.example/a.pdf", NULL, FALSE, NULL);
	/* the host is not the path */
	cand("https://a.png", NULL, FALSE, NULL);
	cand("https://a.example.png/", NULL, FALSE, NULL);
}

static void
test_candidate_hostile(void)
{
	GString *big = g_string_new("https://h.example/");

	/* user info, IPv6 literals, control characters, non-ASCII, spaces */
	cand("https://user:pw@h.example/a.png", NULL, FALSE, NULL);
	cand("https://[::1]/a.png", NULL, FALSE, NULL);
	cand("https://h.example/a\x01.png", NULL, FALSE, NULL);
	cand("https://h.example/a\xc2\xa0.png", NULL, FALSE, NULL);
	cand("https://h.example/\xc3\xa9.png", NULL, FALSE, NULL);
	cand("https://h.example/a%20b.png", NULL, FALSE,
	     "https://h.example/a%20b.png");
	cand("https://h.example/a\tb.png", NULL, FALSE, NULL);
	cand("https://exa mple/a.png", NULL, FALSE, NULL);
	cand("https:///a.png", NULL, FALSE, NULL);
	cand("https://h.example:99999/a.png", NULL, FALSE, NULL);
	/* over the length limit */
	while (big->len < X2_IMG_URL_MAX + 10)
		g_string_append_c(big, 'a');
	g_string_append(big, ".png");
	cand(big->str, NULL, FALSE, NULL);
	g_string_free(big, TRUE);
}

static void
test_max_bytes(void)
{
	g_assert_cmpuint(x2_img_max_bytes(X2_IMG_DEFAULT_MAX_KIB), ==,
	                 5 * 1024 * 1024);
	g_assert_cmpuint(x2_img_max_bytes(0), ==,
	                 (guint64)X2_IMG_DEFAULT_MAX_KIB * 1024);
	g_assert_cmpuint(x2_img_max_bytes(-5), ==,
	                 (guint64)X2_IMG_DEFAULT_MAX_KIB * 1024);
	g_assert_cmpuint(x2_img_max_bytes(1), ==, X2_IMG_MIN_MAX_KIB * 1024);
	g_assert_cmpuint(x2_img_max_bytes(1000000000), ==,
	                 (guint64)X2_IMG_MAX_MAX_KIB * 1024);
	g_assert_cmpuint(x2_img_max_bytes(100), ==, 100 * 1024);
}

static void
test_type_acceptable(void)
{
	g_assert_true(x2_img_type_acceptable("image/png"));
	g_assert_true(x2_img_type_acceptable("image/jpeg"));
	g_assert_true(x2_img_type_acceptable("image/gif"));
	g_assert_true(x2_img_type_acceptable("image/webp"));
	g_assert_true(x2_img_type_acceptable("IMAGE/PNG"));
	g_assert_true(x2_img_type_acceptable("application/octet-stream"));
	g_assert_true(x2_img_type_acceptable(NULL));
	g_assert_true(x2_img_type_acceptable(""));
	g_assert_false(x2_img_type_acceptable("text/html"));
	g_assert_false(x2_img_type_acceptable("image/svg+xml"));
	g_assert_false(x2_img_type_acceptable("application/pdf"));
	g_assert_false(x2_img_type_acceptable("image/"));
	g_assert_false(x2_img_type_acceptable("image/bmp"));
	g_assert_false(x2_img_type_acceptable("video/mp4"));
}

/* ---- sniffing ---- */

static void
put_be32(guchar *p, guint v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static GByteArray *
make_png(guint w, guint h)
{
	static const guchar sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
	guchar b[33];
	GByteArray *a = g_byte_array_new();

	memset(b, 0, sizeof(b));
	memcpy(b, sig, 8);
	put_be32(b + 8, 13);
	memcpy(b + 12, "IHDR", 4);
	put_be32(b + 16, w);
	put_be32(b + 20, h);
	b[24] = 8;
	b[25] = 2;
	g_byte_array_append(a, b, sizeof(b));
	return a;
}

static GByteArray *
make_gif(guint w, guint h)
{
	guchar b[16];
	GByteArray *a = g_byte_array_new();

	memset(b, 0, sizeof(b));
	memcpy(b, "GIF89a", 6);
	b[6] = w;
	b[7] = w >> 8;
	b[8] = h;
	b[9] = h >> 8;
	b[13] = 0x3b;  /* trailer: no frames */
	g_byte_array_append(a, b, sizeof(b));
	return a;
}

/* A GIF with a 2 color global table and @a n frames at (l,t) of size iw x ih,
 * each with one sub-block of data, and a comment extension in front */
static GByteArray *
make_gif_frames(guint w, guint h, guint n, guint l, guint t, guint iw, guint ih)
{
	GByteArray *a = g_byte_array_new();
	guchar hdr[13] = { 'G', 'I', 'F', '8', '9', 'a' };
	static const guchar ext[] = { 0x21, 0xfe, 0x02, 'h', 'i', 0x00 };
	static const guchar table[6] = { 0, 0, 0, 255, 255, 255 };
	guint i;

	hdr[6] = w;
	hdr[7] = w >> 8;
	hdr[8] = h;
	hdr[9] = h >> 8;
	hdr[10] = 0x80;  /* global table of 2 entries */
	g_byte_array_append(a, hdr, sizeof(hdr));
	g_byte_array_append(a, table, sizeof(table));
	g_byte_array_append(a, ext, sizeof(ext));
	for (i = 0; i < n; i++) {
		guchar d[10] = { 0x2c };
		static const guchar data[] = { 2, 1, 0x4c, 0x00 };  /* code size, one sub-block */

		d[1] = l;
		d[2] = l >> 8;
		d[3] = t;
		d[4] = t >> 8;
		d[5] = iw;
		d[6] = iw >> 8;
		d[7] = ih;
		d[8] = ih >> 8;
		g_byte_array_append(a, d, sizeof(d));
		g_byte_array_append(a, data, sizeof(data));
	}
	g_byte_array_append(a, (const guchar *)"\x3b", 1);
	return a;
}

/* SOI, an APP0 segment, a DQT segment, then SOF0 */
static GByteArray *
make_jpeg(guint w, guint h, guchar sof)
{
	static const guchar head[] = {
		0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0,
		1, 0, 1, 0, 0,
		0xff, 0xdb, 0x00, 0x05, 0, 1, 2
	};
	guchar sof_seg[] = { 0xff, sof, 0x00, 0x11, 8, h >> 8, h, w >> 8, w, 3 };
	GByteArray *a = g_byte_array_new();

	g_byte_array_append(a, head, sizeof(head));
	g_byte_array_append(a, sof_seg, sizeof(sof_seg));
	g_byte_array_set_size(a, a->len + 20);
	return a;
}

static GByteArray *
make_webp(const char *fourcc, guint w, guint h)
{
	guchar b[40];
	GByteArray *a = g_byte_array_new();

	memset(b, 0, sizeof(b));
	memcpy(b, "RIFF", 4);
	b[4] = 30;
	memcpy(b + 8, "WEBP", 4);
	memcpy(b + 12, fourcc, 4);
	if (strcmp(fourcc, "VP8 ") == 0) {
		b[23] = 0x9d;
		b[24] = 0x01;
		b[25] = 0x2a;
		b[26] = w;
		b[27] = w >> 8;
		b[28] = h;
		b[29] = h >> 8;
	} else if (strcmp(fourcc, "VP8L") == 0) {
		guint32 bits = (w - 1) | ((h - 1) << 14);

		b[20] = 0x2f;
		b[21] = bits;
		b[22] = bits >> 8;
		b[23] = bits >> 16;
		b[24] = bits >> 24;
	} else {  /* VP8X */
		b[24] = (w - 1);
		b[25] = (w - 1) >> 8;
		b[26] = (w - 1) >> 16;
		b[27] = (h - 1);
		b[28] = (h - 1) >> 8;
		b[29] = (h - 1) >> 16;
	}
	g_byte_array_append(a, b, sizeof(b));
	return a;
}

static void
expect(GByteArray *a, X2ImgType type, guint w, guint h)
{
	guint rw = 0, rh = 0;

	g_assert_cmpint(x2_img_sniff(a->data, a->len, &rw, &rh), ==, type);
	if (type != X2_IMG_NONE) {
		g_assert_cmpuint(rw, ==, w);
		g_assert_cmpuint(rh, ==, h);
	}
	g_byte_array_free(a, TRUE);
}

static void
test_sniff_formats(void)
{
	expect(make_png(640, 480), X2_IMG_PNG, 640, 480);
	expect(make_gif(320, 200), X2_IMG_GIF, 320, 200);
	expect(make_jpeg(1024, 768, 0xc0), X2_IMG_JPEG, 1024, 768);
	expect(make_jpeg(300, 200, 0xc2), X2_IMG_JPEG, 300, 200); /* progressive */
	expect(make_webp("VP8 ", 100, 50), X2_IMG_WEBP, 100, 50);
	expect(make_webp("VP8L", 123, 456), X2_IMG_WEBP, 123, 456);
	expect(make_webp("VP8X", 4000, 3000), X2_IMG_WEBP, 4000, 3000);
}

static void
test_sniff_not_images(void)
{
	static const char *const junk[] = {
		"<html><body>nope</body></html>",
		"<svg xmlns='http://www.w3.org/2000/svg'/>",
		"%PDF-1.7 and more bytes here to be long enough",
		"MZ\x90\x00 an executable header of some length 12345678",
		"BM and a bitmap header that we do not support at all",
		"",
		NULL
	};
	int i;

	for (i = 0; junk[i] != NULL; i++)
		g_assert_cmpint(x2_img_sniff((const guchar *)junk[i], strlen(junk[i]),
		                             NULL, NULL), ==, X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(NULL, 10, NULL, NULL), ==, X2_IMG_NONE);
}

/* GIF frames must lie inside the logical screen and be few; the decoder
 * allocates per frame, so a small file must not claim a huge canvas of frames */
static void
test_sniff_gif_frames(void)
{
	GByteArray *a;

	a = make_gif_frames(100, 80, 3, 0, 0, 100, 80);
	expect(a, X2_IMG_GIF, 100, 80);
	a = make_gif_frames(100, 80, 1, 90, 70, 10, 10);  /* exactly inside */
	expect(a, X2_IMG_GIF, 100, 80);
	a = make_gif_frames(100, 80, 1, 0, 0, 101, 80);
	expect(a, X2_IMG_NONE, 0, 0);
	a = make_gif_frames(100, 80, 1, 0, 0, 100, 81);
	expect(a, X2_IMG_NONE, 0, 0);
	a = make_gif_frames(100, 80, 1, 91, 0, 10, 10);
	expect(a, X2_IMG_NONE, 0, 0);
	a = make_gif_frames(100, 80, 1, 0, 65535, 1, 1);
	expect(a, X2_IMG_NONE, 0, 0);
	a = make_gif_frames(100, 80, 1000, 0, 0, 1, 1);
	expect(a, X2_IMG_GIF, 100, 80);
	a = make_gif_frames(100, 80, 1001, 0, 0, 1, 1);
	expect(a, X2_IMG_NONE, 0, 0);
	/* an unknown block */
	a = make_gif_frames(100, 80, 1, 0, 0, 1, 1);
	a->data[13 + 6] = 0x99;  /* the comment extension's introducer */
	expect(a, X2_IMG_NONE, 0, 0);
	/* cut inside a frame: not judged here, the decoder fails on it */
	a = make_gif_frames(100, 80, 1, 0, 0, 1, 1);
	g_assert_cmpint(x2_img_sniff(a->data, a->len - 3, NULL, NULL), ==,
	                X2_IMG_GIF);
	g_byte_array_free(a, TRUE);
}

static void
test_sniff_truncated(void)
{
	/* every prefix of a valid header shorter than what we need fails */
	GByteArray *png = make_png(10, 10);
	GByteArray *gif = make_gif(10, 10);
	GByteArray *webp = make_webp("VP8X", 10, 10);
	GByteArray *jpeg = make_jpeg(10, 10, 0xc0);
	gsize i;

	for (i = 0; i < 24; i++)
		g_assert_cmpint(x2_img_sniff(png->data, i, NULL, NULL), ==,
		                X2_IMG_NONE);
	for (i = 0; i < 10; i++)
		g_assert_cmpint(x2_img_sniff(gif->data, i, NULL, NULL), ==,
		                X2_IMG_NONE);
	for (i = 0; i < 30; i++)
		g_assert_cmpint(x2_img_sniff(webp->data, i, NULL, NULL), ==,
		                X2_IMG_NONE);
	/* the SOF segment ends 10 bytes after its marker */
	for (i = 0; i < 27 + 2 + 7; i++)
		g_assert_cmpint(x2_img_sniff(jpeg->data, i, NULL, NULL), ==,
		                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(jpeg->data, jpeg->len, NULL, NULL), ==,
	                X2_IMG_JPEG);
	g_byte_array_free(png, TRUE);
	g_byte_array_free(gif, TRUE);
	g_byte_array_free(webp, TRUE);
	g_byte_array_free(jpeg, TRUE);
}

static void
test_sniff_bomb(void)
{
	/* a small file that claims a huge picture is refused up front */
	expect(make_png(100000, 100000), X2_IMG_NONE, 0, 0);
	expect(make_png(X2_IMG_MAX_SIDE + 1, 10), X2_IMG_NONE, 0, 0);
	expect(make_png(0, 10), X2_IMG_NONE, 0, 0);
	expect(make_png(10, 0), X2_IMG_NONE, 0, 0);
	expect(make_png(5000, 5000), X2_IMG_NONE, 0, 0);      /* 25 Mpx */
	expect(make_png(4800, 5000), X2_IMG_PNG, 4800, 5000); /* exactly 24 Mpx */
	expect(make_gif(65535, 65535), X2_IMG_NONE, 0, 0);
	expect(make_jpeg(65535, 65535, 0xc0), X2_IMG_NONE, 0, 0);
	expect(make_jpeg(0, 0, 0xc0), X2_IMG_NONE, 0, 0);
	expect(make_webp("VP8X", 16777216, 16777216), X2_IMG_NONE, 0, 0);
	expect(make_webp("VP8L", 16384, 16384), X2_IMG_NONE, 0, 0);
}

static void
test_sniff_jpeg_markers(void)
{
	/* DHT (c4), JPG (c8) and DAC (cc) are not frame headers */
	static const guchar no_sof[] = {
		0xff, 0xd8, 0xff, 0xc4, 0x00, 0x04, 0, 0,
		0xff, 0xc8, 0x00, 0x04, 0, 0,
		0xff, 0xcc, 0x00, 0x04, 0, 0,
		0xff, 0xd9, 0, 0, 0, 0, 0, 0, 0, 0
	};
	/* image data before any frame header */
	static const guchar sos_first[] = {
		0xff, 0xd8, 0xff, 0xda, 0x00, 0x08, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0
	};
	/* a segment length that points beyond the data, and one of 0 or 1 */
	static const guchar far_seg[] = {
		0xff, 0xd8, 0xff, 0xe0, 0xff, 0xff, 0, 0, 0, 0, 0, 0
	};
	static const guchar zero_seg[] = {
		0xff, 0xd8, 0xff, 0xe0, 0x00, 0x00, 0xff, 0xc0, 0, 0, 0, 0, 0
	};
	static const guchar short_sof[] = {
		0xff, 0xd8, 0xff, 0xc0, 0x00, 0x03, 8, 0, 1, 0, 1, 0, 0
	};
	/* fill bytes (extra 0xff) between markers are legal */
	static const guchar filled[] = {
		0xff, 0xd8, 0xff, 0xff, 0xff, 0xc0, 0x00, 0x0b, 8, 0, 20, 0, 30, 1,
		0, 0, 0
	};
	guint w = 0, h = 0;

	g_assert_cmpint(x2_img_sniff(no_sof, sizeof(no_sof), NULL, NULL), ==,
	                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(sos_first, sizeof(sos_first), NULL, NULL), ==,
	                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(far_seg, sizeof(far_seg), NULL, NULL), ==,
	                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(zero_seg, sizeof(zero_seg), NULL, NULL), ==,
	                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(short_sof, sizeof(short_sof), NULL, NULL), ==,
	                X2_IMG_NONE);
	g_assert_cmpint(x2_img_sniff(filled, sizeof(filled), &w, &h), ==,
	                X2_IMG_JPEG);
	g_assert_cmpuint(w, ==, 30);
	g_assert_cmpuint(h, ==, 20);
}

static void
test_sniff_lookalikes(void)
{
	GByteArray *a;

	/* PNG signature but no IHDR first */
	a = make_png(10, 10);
	memcpy(a->data + 12, "IDAT", 4);
	expect(a, X2_IMG_NONE, 0, 0);
	/* PNG IHDR with a wrong length */
	a = make_png(10, 10);
	a->data[11] = 12;
	expect(a, X2_IMG_NONE, 0, 0);
	/* RIFF that is not WebP (a WAV) */
	a = make_webp("VP8X", 10, 10);
	memcpy(a->data + 8, "WAVE", 4);
	expect(a, X2_IMG_NONE, 0, 0);
	/* WebP with an unknown first chunk */
	a = make_webp("VP8X", 10, 10);
	memcpy(a->data + 12, "ANIM", 4);
	expect(a, X2_IMG_NONE, 0, 0);
	/* VP8 without its start code, VP8L without its signature */
	a = make_webp("VP8 ", 10, 10);
	a->data[23] = 0;
	expect(a, X2_IMG_NONE, 0, 0);
	a = make_webp("VP8L", 10, 10);
	a->data[20] = 0;
	expect(a, X2_IMG_NONE, 0, 0);
	/* GIF with a bad version */
	a = make_gif(10, 10);
	a->data[4] = '5';
	expect(a, X2_IMG_NONE, 0, 0);
}

static void
test_filename(void)
{
	g_assert_cmpstr(x2_img_filename(X2_IMG_PNG), ==, "image.png");
	g_assert_cmpstr(x2_img_filename(X2_IMG_JPEG), ==, "image.jpg");
	g_assert_cmpstr(x2_img_filename(X2_IMG_GIF), ==, "image.gif");
	g_assert_cmpstr(x2_img_filename(X2_IMG_WEBP), ==, "image.webp");
	g_assert_cmpstr(x2_img_filename(X2_IMG_NONE), ==, "image");
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/inline_img/candidate/basic", test_candidate_basic);
	g_test_add_func("/inline_img/candidate/rejected", test_candidate_rejected);
	g_test_add_func("/inline_img/candidate/local", test_candidate_local);
	g_test_add_func("/inline_img/candidate/scheme", test_candidate_scheme);
	g_test_add_func("/inline_img/candidate/extension", test_candidate_extension);
	g_test_add_func("/inline_img/candidate/hostile", test_candidate_hostile);
	g_test_add_func("/inline_img/max-bytes", test_max_bytes);
	g_test_add_func("/inline_img/type", test_type_acceptable);
	g_test_add_func("/inline_img/sniff/formats", test_sniff_formats);
	g_test_add_func("/inline_img/sniff/not-images", test_sniff_not_images);
	g_test_add_func("/inline_img/sniff/gif-frames", test_sniff_gif_frames);
	g_test_add_func("/inline_img/sniff/truncated", test_sniff_truncated);
	g_test_add_func("/inline_img/sniff/bomb", test_sniff_bomb);
	g_test_add_func("/inline_img/sniff/jpeg-markers", test_sniff_jpeg_markers);
	g_test_add_func("/inline_img/sniff/lookalikes", test_sniff_lookalikes);
	g_test_add_func("/inline_img/filename", test_filename);
	return g_test_run();
}
