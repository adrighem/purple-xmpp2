/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file styling.h XEP-0393 Message Styling, receiving side (pure logic)
 *
 * Turns the plain body of a message into libpurple's HTML subset: strong
 * (*), emphasis (_), strike through (~), preformatted spans (`) and blocks
 * (```), and quotations (>).  The parser follows the XEP: blocks first, then
 * spans inside plain and quoted lines, no spans across lines, span
 * directives not next to white space, the same directive never nested in
 * itself, nothing styled inside preformatted text, lazy matching.  The
 * directive characters stay visible (XEP-0393 section 8, "RECOMMENDED that
 * styling directives be displayed"), inside the tag of the text they style.
 *
 * Every character of the body goes through HTML escaping; the only markup in
 * the result is the fixed tags written here.  Only <glib.h> is used.
 */
#ifndef XMPP2_CORE_STYLING_H_
#define XMPP2_CORE_STYLING_H_

#include <glib.h>

/** Longer bodies are left unstyled (the work is bounded, not the message). */
#define X2_STYLING_MAX_BODY (64 * 1024)

/** Quotation nesting that is still parsed; deeper levels stay plain text. */
#define X2_STYLING_MAX_DEPTH 8

/**
 * Renders @a body (UTF-8 text) as HTML with lines joined by "<br>".
 *
 * @return A newly allocated HTML string, or NULL when there is nothing to
 *         style (no span, block or quotation was found), when @a body is
 *         not valid UTF-8, empty, or longer than ::X2_STYLING_MAX_BODY.  The
 *         caller then falls back to its normal escaping, so plain messages
 *         are never touched.
 */
char *x2_styling_render(const char *body);

#endif /* XMPP2_CORE_STYLING_H_ */
