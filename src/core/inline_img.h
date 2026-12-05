/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file inline_img.h Inline images from shared links (pure logic)
 *
 * Decides which messages are "a shared image" (the body is exactly one
 * link, optionally repeated in a XEP-0066 jabber:x:oob element) and vets the
 * downloaded bytes: magic-byte sniffing of PNG, JPEG, GIF and WebP with the
 * pixel size read from the header.  Only <glib.h> and core/upload_proto.h
 * (the URL parser) are used, so this file is unit tested without libpurple's
 * core.  Everything it is given comes from a contact or a room: it
 * trusts nothing.
 */
#ifndef XMPP2_CORE_INLINE_IMG_H_
#define XMPP2_CORE_INLINE_IMG_H_

#include <glib.h>

/** Longest link we consider. */
#define X2_IMG_URL_MAX 2048

/** Default and bounds of the size cap (account option, in KiB). */
#define X2_IMG_DEFAULT_MAX_KIB 5120
#define X2_IMG_MIN_MAX_KIB 16
#define X2_IMG_MAX_MAX_KIB (32 * 1024)

/** Largest picture we hand to the image decoder, in pixels (decompression bombs). */
#define X2_IMG_MAX_PIXELS (24u * 1000u * 1000u)

/** Most frames of a GIF we accept. */
#define X2_IMG_GIF_MAX_FRAMES 1000

/** Largest side of a picture, in pixels. */
#define X2_IMG_MAX_SIDE 16384u

typedef enum {
	X2_IMG_NONE,
	X2_IMG_PNG,
	X2_IMG_JPEG,
	X2_IMG_GIF,
	X2_IMG_WEBP
} X2ImgType;

/**
 * Is this message a shared image link?  @a body is the text of the message
 * (may be NULL or empty), @a oob_url the <url/> of its jabber:x:oob element
 * (may be NULL).
 *
 * Yes when the trimmed body is exactly one link without any white space and,
 * if there is an OOB url, equal to it (a message that shows one link and
 * fetches another is not shared as an image); or when the body is empty and
 * there is an OOB url (it is shown as a link then).  The link must be https,
 * or http if @a allow_http, with an image file extension (.png, .jpg, .jpeg,
 * .gif, .webp, case-insensitive, in the path): anything else, such as
 * aesgcm:// (encrypted media is lurch's), is not fetched, so that arbitrary
 * links are never probed.  A link to a local or private host (localhost,
 * loopback, private, link-local, CGNAT or unique-local address, see
 * x2_upload_host_is_local()) is refused unless @a allow_local (tests only):
 * a link in a message must not make us send a request into the user's
 * network.
 *
 * @return The link to fetch (newly allocated), or NULL.
 */
char *x2_img_candidate(const char *body, const char *oob_url,
                       gboolean allow_http, gboolean allow_local);

/** The size cap in bytes for the account option value (clamped, KiB). */
guint64 x2_img_max_bytes(int kib);

/**
 * Is a Content-Type (lower case, no parameters, NULL if absent) acceptable
 * for a fetch?  image/png, jpeg, gif and webp, and the generic types
 * servers use for files they cannot name (application/octet-stream,
 * binary/octet-stream, absent): the bytes decide, see x2_img_sniff().
 * Everything else, svg and html included, is not.
 */
gboolean x2_img_type_acceptable(const char *content_type);

/**
 * Looks at the bytes of a downloaded file.
 *
 * @param[out] w,h  Pixel size from the header (may be NULL).
 * @return The format, or X2_IMG_NONE if it is none of PNG, JPEG, GIF or
 *         WebP, if the header is truncated or inconsistent, or if the
 *         picture is larger than ::X2_IMG_MAX_PIXELS or ::X2_IMG_MAX_SIDE.
 *         A GIF is also refused when a frame lies outside its logical
 *         screen, when it has more than ::X2_IMG_GIF_MAX_FRAMES frames or an
 *         unknown block.
 */
X2ImgType x2_img_sniff(const guchar *data, gsize len, guint *w, guint *h);

/** A file name for the image store, such as "image.png". */
const char *x2_img_filename(X2ImgType type);

#endif /* XMPP2_CORE_INLINE_IMG_H_ */
