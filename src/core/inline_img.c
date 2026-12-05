/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file inline_img.c Inline images from shared links (pure logic), see
 * inline_img.h
 */
#include "inline_img.h"

#include <string.h>

#include "upload_proto.h"

/* ---- which messages are a shared image ---- */

/* A link we would put on the wire: printable ASCII only, no white space */
static gboolean
link_chars_ok(const char *s)
{
	for (; *s != '\0'; s++)
		if ((guchar)*s <= 0x20 || (guchar)*s >= 0x7f)
			return FALSE;
	return TRUE;
}

/* Does the path (before any query) end in an image file extension? */
static gboolean
path_has_image_ext(const char *path)
{
	static const char *const exts[] = { ".png", ".jpg", ".jpeg", ".gif",
	                                    ".webp", NULL };
	gsize len = strcspn(path, "?");
	int i;

	for (i = 0; exts[i] != NULL; i++) {
		gsize el = strlen(exts[i]);

		/* a file name, not just the extension: ".png" alone is not one */
		if (len > el && path[len - el - 1] != '/' &&
		    g_ascii_strncasecmp(path + len - el, exts[i], el) == 0)
			return TRUE;
	}
	return FALSE;
}

char *
x2_img_candidate(const char *body, const char *oob_url, gboolean allow_http,
                 gboolean allow_local)
{
	char *b, *o = NULL, *url = NULL;
	X2UploadUrl parsed;
	gboolean ok;

	b = g_strstrip(g_strdup(body ? body : ""));
	if (oob_url != NULL)
		o = g_strstrip(g_strdup(oob_url));

	if (*b == '\0') {
		/* only an OOB url: the message shows it as a link */
		if (o != NULL && *o != '\0') {
			url = o;
			o = NULL;
		}
	} else if (o == NULL || *o == '\0' || strcmp(o, b) == 0) {
		url = b;
		b = NULL;
	}
	g_free(b);
	g_free(o);
	if (url == NULL)
		return NULL;

	if (strlen(url) > X2_IMG_URL_MAX || !link_chars_ok(url) ||
	    !(g_ascii_strncasecmp(url, "https://", 8) == 0 ||
	      (allow_http && g_ascii_strncasecmp(url, "http://", 7) == 0))) {
		g_free(url);
		return NULL;
	}
	ok = x2_upload_url_parse(url, &parsed, NULL) &&
	     path_has_image_ext(parsed.path) &&
	     (allow_local || !x2_upload_host_is_local(parsed.host));
	x2_upload_url_clear(&parsed);
	if (!ok) {
		g_free(url);
		return NULL;
	}
	return url;
}

guint64
x2_img_max_bytes(int kib)
{
	if (kib < X2_IMG_MIN_MAX_KIB)
		kib = kib <= 0 ? X2_IMG_DEFAULT_MAX_KIB : X2_IMG_MIN_MAX_KIB;
	if (kib > X2_IMG_MAX_MAX_KIB)
		kib = X2_IMG_MAX_MAX_KIB;
	return (guint64)kib * 1024;
}

gboolean
x2_img_type_acceptable(const char *t)
{
	static const char *const ok[] = {
		"image/png", "image/jpeg", "image/jpg", "image/pjpeg", "image/gif",
		"image/webp", "image/x-png", "application/octet-stream",
		"binary/octet-stream", NULL
	};
	int i;

	if (t == NULL || *t == '\0')
		return TRUE;
	for (i = 0; ok[i] != NULL; i++)
		if (g_ascii_strcasecmp(t, ok[i]) == 0)
			return TRUE;
	return FALSE;
}

/* ---- magic bytes and header sizes ---- */

static guint
be32(const guchar *p)
{
	return ((guint)p[0] << 24) | ((guint)p[1] << 16) | ((guint)p[2] << 8) | p[3];
}

static guint
be16(const guchar *p)
{
	return ((guint)p[0] << 8) | p[1];
}

static guint
le16(const guchar *p)
{
	return ((guint)p[1] << 8) | p[0];
}

static guint
le24(const guchar *p)
{
	return ((guint)p[2] << 16) | ((guint)p[1] << 8) | p[0];
}

static gboolean
png_size(const guchar *d, gsize len, guint *w, guint *h)
{
	static const guchar sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };

	if (len < 24 || memcmp(d, sig, 8) != 0 || be32(d + 8) != 13 ||
	    memcmp(d + 12, "IHDR", 4) != 0)
		return FALSE;
	*w = be32(d + 16);
	*h = be32(d + 20);
	return TRUE;
}

/* Skips the data sub-blocks at @a pos (size byte, data, ... 0); the offset
 * after the terminator, or 0 if the data ends first */
static gsize
gif_skip_subblocks(const guchar *d, gsize len, gsize pos)
{
	while (pos < len) {
		guchar n = d[pos++];

		if (n == 0)
			return pos;
		pos += n;
	}
	return 0;
}

/*
 * Walks the blocks after the logical screen: every image descriptor must lie
 * inside the screen (the decoder allocates per frame), there are at most
 * X2_IMG_GIF_MAX_FRAMES of them, and every block is a known kind.  A file
 * that ends before its trailer is not refused here: the decoder fails on it,
 * and a header-only prefix has no frame to judge.
 */
static gboolean
gif_frames_ok(const guchar *d, gsize len, guint w, guint h)
{
	gsize pos = 13;
	guint frames = 0;

	if (d[10] & 0x80) {
		pos += 3u << ((d[10] & 7) + 1);  /* global color table */
	}
	while (pos < len) {
		guchar b = d[pos++];

		if (b == 0x3b)  /* trailer */
			return TRUE;
		if (b == 0x21) {  /* extension: label, sub-blocks */
			if (pos >= len)
				return TRUE;
			pos = gif_skip_subblocks(d, len, pos + 1);
		} else if (b == 0x2c) {  /* image descriptor */
			guint l, t, iw, ih;

			if (pos + 9 > len)
				return TRUE;
			l = le16(d + pos);
			t = le16(d + pos + 2);
			iw = le16(d + pos + 4);
			ih = le16(d + pos + 6);
			if (++frames > X2_IMG_GIF_MAX_FRAMES ||
			    (guint64)l + iw > w || (guint64)t + ih > h)
				return FALSE;
			pos += 9;
			if (d[pos - 1] & 0x80)  /* local color table */
				pos += 3u << ((d[pos - 1] & 7) + 1);
			pos++;  /* LZW minimum code size */
			if (pos >= len)
				return TRUE;
			pos = gif_skip_subblocks(d, len, pos);
		} else {
			return FALSE;
		}
		if (pos == 0)
			return TRUE;  /* data ends inside a block */
	}
	return TRUE;
}

static gboolean
gif_size(const guchar *d, gsize len, guint *w, guint *h)
{
	if (len < 10 || (memcmp(d, "GIF87a", 6) != 0 && memcmp(d, "GIF89a", 6) != 0))
		return FALSE;
	*w = le16(d + 6);
	*h = le16(d + 8);
	if (len >= 13 && !gif_frames_ok(d, len, *w, *h))
		return FALSE;
	return TRUE;
}

/* Start Of Frame markers carry the size; C4, C8 and CC do not */
static gboolean
jpeg_is_sof(guchar m)
{
	return m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc;
}

static gboolean
jpeg_size(const guchar *d, gsize len, guint *w, guint *h)
{
	gsize pos = 2;

	if (len < 4 || d[0] != 0xff || d[1] != 0xd8 || d[2] != 0xff)
		return FALSE;
	while (pos + 4 <= len) {
		guchar m;
		guint seg;

		if (d[pos] != 0xff)
			return FALSE;
		while (pos < len && d[pos] == 0xff)
			pos++;  /* fill bytes */
		if (pos >= len)
			return FALSE;
		m = d[pos++];
		if (m == 0x01 || (m >= 0xd0 && m <= 0xd7))
			continue;  /* markers without a length */
		if (m == 0xd8 || m == 0xd9 || m == 0xda || m == 0x00)
			return FALSE;  /* no frame header before the image data */
		if (pos + 2 > len)
			return FALSE;
		seg = be16(d + pos);
		if (seg < 2)
			return FALSE;
		if (jpeg_is_sof(m)) {
			if (seg < 8 || pos + 7 > len)
				return FALSE;
			*h = be16(d + pos + 3);
			*w = be16(d + pos + 5);
			return TRUE;
		}
		pos += seg;
	}
	return FALSE;
}

static gboolean
webp_size(const guchar *d, gsize len, guint *w, guint *h)
{
	if (len < 30 || memcmp(d, "RIFF", 4) != 0 || memcmp(d + 8, "WEBP", 4) != 0)
		return FALSE;
	if (memcmp(d + 12, "VP8 ", 4) == 0) {
		/* frame tag (3 bytes), start code 9d 01 2a, 14-bit sizes */
		if (d[23] != 0x9d || d[24] != 0x01 || d[25] != 0x2a)
			return FALSE;
		*w = le16(d + 26) & 0x3fff;
		*h = le16(d + 28) & 0x3fff;
		return TRUE;
	}
	if (memcmp(d + 12, "VP8L", 4) == 0) {
		guint32 bits;

		if (d[20] != 0x2f)
			return FALSE;
		bits = (guint32)d[21] | ((guint32)d[22] << 8) |
		       ((guint32)d[23] << 16) | ((guint32)d[24] << 24);
		*w = (bits & 0x3fff) + 1;
		*h = ((bits >> 14) & 0x3fff) + 1;
		return TRUE;
	}
	if (memcmp(d + 12, "VP8X", 4) == 0) {
		*w = le24(d + 24) + 1;
		*h = le24(d + 27) + 1;
		return TRUE;
	}
	return FALSE;
}

X2ImgType
x2_img_sniff(const guchar *data, gsize len, guint *w, guint *h)
{
	X2ImgType t = X2_IMG_NONE;
	guint ww = 0, hh = 0;

	if (data == NULL)
		return X2_IMG_NONE;
	if (png_size(data, len, &ww, &hh))
		t = X2_IMG_PNG;
	else if (jpeg_size(data, len, &ww, &hh))
		t = X2_IMG_JPEG;
	else if (gif_size(data, len, &ww, &hh))
		t = X2_IMG_GIF;
	else if (webp_size(data, len, &ww, &hh))
		t = X2_IMG_WEBP;
	if (t == X2_IMG_NONE)
		return X2_IMG_NONE;
	if (ww == 0 || hh == 0 || ww > X2_IMG_MAX_SIDE || hh > X2_IMG_MAX_SIDE ||
	    (guint64)ww * hh > X2_IMG_MAX_PIXELS)
		return X2_IMG_NONE;
	if (w != NULL)
		*w = ww;
	if (h != NULL)
		*h = hh;
	return t;
}

const char *
x2_img_filename(X2ImgType type)
{
	switch (type) {
	case X2_IMG_PNG:
		return "image.png";
	case X2_IMG_JPEG:
		return "image.jpg";
	case X2_IMG_GIF:
		return "image.gif";
	case X2_IMG_WEBP:
		return "image.webp";
	default:
		return "image";
	}
}
