/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file fallback.h XEP-0428 Fallback Indication (pure logic)
 *
 * A message can mark parts of its <body/> as a fallback for clients that do
 * not understand an extension (reply quotes, retraction notices).  A client
 * that does understand the extension removes those parts.  Only <glib.h> and
 * libpurple's xmlnode.h are used.
 */
#ifndef XMPP2_CORE_FALLBACK_H_
#define XMPP2_CORE_FALLBACK_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_FALLBACK "urn:xmpp:fallback:0"

/**
 * Removes the fallback body text for one extension from a message.
 *
 * Looks at every <fallback xmlns='urn:xmpp:fallback:0' for='@a for_ns'/>
 * child.  Its <body start='S' end='E'/> children name a range of the first
 * <body/> of the message, counted in Unicode code points (XEP-0426), S
 * included, E excluded.  A <body/> child without start and end, or a
 * <fallback/> without <body/> children, marks the whole body; a missing
 * start counts as 0, a missing end as the end of the body.  Overlapping
 * ranges are merged.  A range that is not a number, has start > end, or
 * reaches past the end of the body is ignored, and nothing is removed for a
 * body that is not valid UTF-8, so a bad sender cannot cut text it does not
 * own.  <subject/> ranges are ignored.
 *
 * On success the text of <body/> is replaced and the XHTML-IM alternative is
 * dropped (it would be shown instead of the plain text and still carry the
 * fallback).  The remaining text is not trimmed.
 *
 * @param for_ns   The extension, e.g. "urn:xmpp:reply:0".
 * @param removed  If not NULL, receives the removed text (ranges joined in
 *                 body order) as a newly allocated string, only when TRUE
 *                 is returned.
 * @return TRUE if the body was changed.
 */
gboolean x2_fallback_strip(xmlnode *message, const char *for_ns,
                           char **removed);

/**
 * Sets the text of the first <body/> (it is created if there is none), keeps
 * its namespace and drops the XHTML-IM alternative, which would be shown
 * instead of @a text.  An empty text leaves an empty <body/>.
 */
void x2_fallback_set_body(xmlnode *message, const char *text);

/**
 * Cuts the code point range [start, end) out of @a text.  Exposed for tests.
 *
 * @return A newly allocated string, or NULL if the range is invalid or the
 *         text is not valid UTF-8.
 */
char *x2_fallback_cut(const char *text, gsize start, gsize end);

#endif /* XMPP2_CORE_FALLBACK_H_ */
