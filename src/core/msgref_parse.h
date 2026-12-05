/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_parse.h Messages that refer to other messages: parse, build
 *
 * XEP-0444 reactions, XEP-0424 retraction (also as moderation, XEP-0425) and
 * XEP-0461 replies, plus the text helpers to quote the referenced message.
 * Only <glib.h> and libpurple's xmlnode.h are used, no connection state, so
 * this file is unit tested without a running libpurple core.
 */
#ifndef XMPP2_CORE_MSGREF_PARSE_H_
#define XMPP2_CORE_MSGREF_PARSE_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_REACTIONS "urn:xmpp:reactions:0"
#define X2_NS_RETRACT "urn:xmpp:message-retract:1"
#define X2_NS_MODERATE "urn:xmpp:message-moderate:1"
#define X2_NS_REPLY "urn:xmpp:reply:0"
#define X2_NS_HINTS "urn:xmpp:hints"

/** At most this many reactions of one message are used. */
#define X2_REACTIONS_MAX 16

/** Longest id of a referenced message that we accept or send, in bytes. */
#define X2_MSGREF_ID_MAX 512

/* ---- text helpers ---- */

/**
 * A short, single line excerpt of a message for a notice: control
 * characters, line breaks and runs of white space become one space, bidi
 * override characters are dropped, the ends are trimmed, and the result is
 * cut after @a max_cp code points with "…" appended.
 *
 * @return A newly allocated string, or NULL if nothing printable is left or
 *         the text is not valid UTF-8.
 */
char *x2_msgref_snippet(const char *text, guint max_cp);

/* ---- XEP-0444 reactions ---- */

typedef struct {
	char *id;          /* the message reacted to */
	GPtrArray *emojis; /* validated and unique, in the order sent */
} X2Reactions;

/**
 * TRUE if @a s is acceptable as one reaction: valid UTF-8, 1 to 64 bytes, no
 * control character, white space or ASCII letter.  This is a cheap guard,
 * not the Unicode TR51 emoji test; digits, # and * pass for keycaps.
 */
gboolean x2_reaction_valid(const char *s);

/**
 * Parses the first <reactions/> of a message.  Invalid and repeated
 * reactions are dropped (the rest stays), at most X2_REACTIONS_MAX are
 * kept.  An empty set is a valid result: it removes the sender's reactions.
 *
 * @return FALSE if there is no <reactions/> or its id is missing, empty or
 *         longer than X2_MSGREF_ID_MAX; @a out is then untouched.
 *         Release with x2_reactions_clear().
 */
gboolean x2_reactions_parse(const xmlnode *message, X2Reactions *out);

void x2_reactions_clear(X2Reactions *r);

/**
 * The set as one string for comparisons: the reactions sorted and joined by
 * a newline ("" for the empty set).  Free with g_free().
 */
char *x2_reactions_canonical(const X2Reactions *r);

/**
 * Builds a reactions message (without id and origin-id, see
 * x2_msg_prepare_outgoing()).
 *
 * @param to        Recipient JID (a room for @a groupchat).
 * @param target    Reference id: the stanza-id of the room in a group chat,
 *                  else the origin-id or id of the message.
 * @param emojis    NULL-terminated, each valid; NULL or empty removes ours.
 * @return A new <message/>, or NULL if an emoji is invalid or there are more
 *         than X2_REACTIONS_MAX.
 */
xmlnode *x2_reactions_new_message(const char *to, gboolean groupchat,
                                  const char *target,
                                  const char *const *emojis);

#endif /* XMPP2_CORE_MSGREF_PARSE_H_ */
