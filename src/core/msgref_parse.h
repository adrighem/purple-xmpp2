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
/* the experimental forms of XEP-0424/0425 that older servers still send */
#define X2_NS_FASTEN "urn:xmpp:fasten:0"
#define X2_NS_RETRACT_0 "urn:xmpp:message-retract:0"
#define X2_NS_MODERATE_0 "urn:xmpp:message-moderate:0"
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

/** Longest name of a sender shown in a notice, in code points. */
#define X2_MSGREF_NAME_CP 64

/**
 * A nick, alias or JID for a notice or a quote line: the same cleaning as
 * x2_msgref_snippet() (control characters and line breaks become a space,
 * bidi overrides are dropped, trimmed), cut after ::X2_MSGREF_NAME_CP code
 * points.  A nick comes from any room occupant, so it must not reorder or
 * hide the text around it.
 *
 * @return A newly allocated string, or NULL if nothing printable is left
 *         (the caller shows a generic name).
 */
char *x2_msgref_clean_name(const char *name);

/**
 * TRUE if @a message refers to another message without text of its own to
 * show: it has a valid <reactions/> or a retraction or moderation (the forms
 * x2_reactions_parse() and x2_retract_parse() read).  The mam module keeps
 * such a message in the catch-up queue like a message with a body, so it is
 * never handled before the message it refers to.
 */
gboolean x2_msgref_is_reference(const xmlnode *message);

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

/* ---- XEP-0424 retraction, XEP-0425 moderation ---- */

/** Body of the fallback message we send with a retraction (XEP-0424). */
#define X2_RETRACT_FALLBACK_BODY \
	"/me retracted a previous message, but it's unsupported by your client."

typedef struct {
	char *id;          /* the message retracted */
	char *reason;      /* optional text, or NULL */
	gboolean moderated; /* a moderator's retraction (XEP-0425), not the author's */
	char *by;          /* moderator as the room names it, or NULL */
} X2Retract;

/**
 * Parses a retraction: <retract xmlns='urn:xmpp:message-retract:1' id=X/>,
 * with a <moderated xmlns='urn:xmpp:message-moderate:1' by=OCCUPANT/> child
 * when a moderator removed the message, and an optional <reason/> in either.
 * The experimental forms are understood too: <apply-to
 * xmlns='urn:xmpp:fasten:0' id=X/> holding <retract
 * xmlns='urn:xmpp:message-retract:0'/> or <moderated
 * xmlns='urn:xmpp:message-moderate:0' by=OCCUPANT/>.
 *
 * This only reads the stanza: whether the sender may retract the message,
 * or the room really sent a moderation, is for the caller to decide.
 *
 * @return FALSE if there is no retraction or its id is missing, empty or
 *         longer than X2_MSGREF_ID_MAX; @a out is then untouched.
 *         Release with x2_retract_clear().
 */
gboolean x2_retract_parse(const xmlnode *message, X2Retract *out);

void x2_retract_clear(X2Retract *r);

/**
 * Builds the retraction of the message @a id for @a to, with the fallback
 * indication and body (XEP-0428), without id and origin-id.  @a id is the
 * stanza-id of the room in a group chat, else the origin-id or id.  A 1:1
 * message also gets a <store/> hint.
 */
xmlnode *x2_retract_new_message(const char *to, gboolean groupchat,
                                const char *id);

/* ---- XEP-0461 replies ---- */

typedef struct {
	char *id;          /* the message replied to */
	char *to;          /* its author as the sender names it, or NULL */
} X2Reply;

/**
 * Parses the first <reply xmlns='urn:xmpp:reply:0' id=X to=JID/>.
 *
 * @return FALSE if there is none or its id is missing, empty or longer than
 *         X2_MSGREF_ID_MAX; @a out is then untouched.  Release with
 *         x2_reply_clear().
 */
gboolean x2_reply_parse(const xmlnode *message, X2Reply *out);

void x2_reply_clear(X2Reply *r);

/**
 * The text of a reply fallback without its quoting: leading ">" markers and
 * spaces are removed from every line, and a first line that only names the
 * author ("Anna wrote:") is dropped when more lines follow.
 *
 * @return A newly allocated string (possibly empty), NULL for invalid UTF-8.
 */
char *x2_reply_unquote(const char *fallback_text);

#endif /* XMPP2_CORE_MSGREF_PARSE_H_ */
