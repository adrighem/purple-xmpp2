/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref.h Messages that refer to other messages (libpurple glue)
 *
 * XEP-0444 reactions, XEP-0424 retraction, XEP-0425 moderation and XEP-0461
 * replies (ARCHITECTURE 7.13 to 7.16).
 *
 * msgref.c: registry entry, inbound dispatch, bookkeeping and the outbound
 * hook.  msgref_retract.c: retractions and moderations.  msgref_text.c: the
 * texts of the notices.  msgref_show.c: writing a
 * notice into a conversation.  msgref_cmd.c: the /react and /retract
 * commands.  The pure parsers are core/msgref_parse.c, core/reactlog.c and
 * core/fallback.c; the log of quoted messages is core/corrlog.c, shared with
 * the correction module (ARCHITECTURE 7.6).
 */
#ifndef XMPP2_EXT_MSGREF_H_
#define XMPP2_EXT_MSGREF_H_

#include <time.h>
#include <glib.h>

#include "core/corrlog.h"
#include "core/dedup.h"
#include "core/msgref_parse.h"
#include "core/reactlog.h"
#include "ext/ext.h"

/** Registry entry, listed in the table in ext.c. */
extern const X2Ext x2_ext_msgref;

/** Longest quote of a referenced message in a notice, in code points. */
#define X2_MSGREF_QUOTE_CP 60

/** Per-stream state of the module (priv slot). */
typedef struct {
	X2ReactLog *reactions;     /* newest reaction set per sender and message */
	/* conversation -> reference id (see x2_msgref_last_received()) */
	GHashTable *last_recv;
	/* conversation -> reference id of our newest message, for /retract */
	GHashTable *own_ref;
	/* room -> id of our newest message that the room has not echoed yet */
	GHashTable *own_pending;
	X2Dedup *retracted;        /* "conversation\nid" of messages already
	                            * reported as retracted */
} X2MsgrefState;

X2MsgrefState *x2_msgref_state(JabberStream *js);

/**
 * The id under which the other side knows the newest message that came in
 * the conversation @a peer (X2Msg::peer): the origin-id or id in 1:1, the
 * stanza-id stamped by the room in a group chat.  NULL if none.
 */
const char *x2_msgref_last_received(JabberStream *js, const char *peer);

/** Same for our own newest message (what /retract takes back), NULL if none. */
const char *x2_msgref_last_own(JabberStream *js, const char *peer);

/** Forgets our newest message of @a peer once it was retracted. */
void x2_msgref_forget_own(JabberStream *js, const char *peer);

/* ---- msgref_text.c: notice texts, escaped, ready for a conversation ---- */

/**
 * "Alice reacted 👍 to: “quote”".  @a emojis is the set joined for display,
 * "" for taken back reactions.  @a quote may be NULL (unknown message).
 * @a self: the reaction is ours ("You reacted").
 */
char *x2_msgref_text_reaction(const char *who, gboolean self,
                              const char *emojis, const char *quote);

/**
 * "Alice retracted a message: 'quote'" (@a quote may be NULL);
 * "You retracted..." when @a self.
 */
char *x2_msgref_text_retract(const char *who, gboolean self,
                             const char *quote);

/**
 * "Message from Alice removed by moderator Bob (reason): 'quote'".
 * Every argument may be NULL; without a name the sentence says "a
 * moderator" or "a message".
 */
char *x2_msgref_text_moderated(const char *author, const char *moderator,
                               const char *reason, const char *quote);

/**
 * The line that precedes the text of a reply in the body: an arrow, the
 * author (may be NULL) and the quote, then a newline.  Plain text, NOT
 * markup: it goes into <body/>, which the delivery code escapes.
 */
char *x2_msgref_reply_marker(const char *who, const char *quote);

/**
 * Remembers that @a sender retracted the message @a id of @a peer and
 * that it was reported.  The sender is part of the key: a retraction of an
 * original we never saw cannot be checked, and a forged one must not use up
 * the report of the genuine author's later one.  @a sender is NULL for a
 * moderation, which is the room's own act.
 * @return FALSE if it was reported already (then show nothing).
 */
gboolean x2_msgref_retraction_is_new(JabberStream *js, const char *peer,
                                     const char *id, const char *sender);

/* ---- msgref_retract.c ---- */

/**
 * Shows a retraction by the author, if @a sender wrote the logged original
 * (or the original is unknown): see ARCHITECTURE 7.14.  Anything else is
 * dropped with a warning.
 */
void x2_msgref_show_retraction(JabberStream *js, X2CorrLog *log,
                               const X2Msg *m, const char *from,
                               const char *sender, gboolean groupchat,
                               const X2Retract *t);

/** Shows a moderation, only if it comes from the bare JID of its room. */
void x2_msgref_show_moderation(JabberStream *js, X2CorrLog *log,
                               const X2Msg *m, const char *from,
                               const X2Retract *t);

/* ---- msgref_show.c: libpurple side ---- */

/**
 * The name to show for the author of @a m: "You" for what we sent from
 * another device, the nick in a room, else the alias of the contact.  Every
 * name is cleaned with x2_msgref_clean_name(): a nick is the occupant's
 * choice.
 */
char *x2_msgref_display_name(JabberStream *js, const X2Msg *m,
                             const char *from);

/**
 * Writes a system line (markup) into the IM conversation @a peer or, for
 * @a groupchat, into the open room; a room that is not open gets none.
 *
 * These lines are written for messages the module consumed before
 * serv_got_im(), so the privacy checks of libpurple never ran for them: a
 * 1:1 peer that purple_privacy_check() refuses gets no line, and a
 * conversation is only created for a contact of the buddy list, never for a
 * stranger (a stranger can then not open a window by sending a reaction).
 * Otherwise the line goes into the conversation that exists, or is dropped
 * with a debug message.
 */
void x2_msgref_notice(JabberStream *js, const char *peer, gboolean groupchat,
                      time_t ts, gboolean delayed, const char *markup);

/** The commands. */
void x2_msgref_cmd_register(void);
void x2_msgref_cmd_unregister(void);

#endif /* XMPP2_EXT_MSGREF_H_ */
