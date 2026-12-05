/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file corrlog.h Who wrote which message id (XEP-0308 sender check)
 *
 * A bounded log of (conversation, message id) -> author, plus the id of the
 * last message we sent per conversation for the /correct command.  A second,
 * equally bounded table keeps what the features that quote a message need
 * (display name of the author and the start of the text), see
 * x2_corrlog_set_info().  Pure logic, no libpurple.
 */
#ifndef XMPP2_CORE_CORRLOG_H_
#define XMPP2_CORE_CORRLOG_H_

#include <glib.h>

typedef struct _X2CorrLog X2CorrLog;

typedef enum {
	X2_CORR_OK,        /* original known, same author */
	X2_CORR_UNKNOWN,   /* original never seen in this conversation */
	X2_CORR_MISMATCH   /* original known, other author: forged */
} X2CorrVerdict;

/**
 * Longest message id the log keeps.  Ids come from the other side: without a
 * cap the log could hold megabytes per entry.  A longer id is not recorded
 * and never found (a check says UNKNOWN).
 */
#define X2_CORRLOG_ID_MAX 256

/** Keeps at most @a capacity message ids, the oldest are forgotten first. */
X2CorrLog *x2_corrlog_new(guint capacity);
void x2_corrlog_free(X2CorrLog *log);

/** Remembers that @a sender wrote message @a id in conversation @a peer. */
void x2_corrlog_record(X2CorrLog *log, const char *peer, const char *id,
                       const char *sender);

/**
 * Stanza-ids (stamped by an archive or a room, trusted, see 7.3) live in
 * their own key space, apart from the ids the sender of a message chose
 * itself (id, origin-id): otherwise an occupant could
 * give its own message the id of a stanza-id it expects, and the first
 * entry of a key stands.  Corrections (XEP-0308) refer to the sender's own
 * ids, references in a room (reactions, retractions, replies) to the
 * stanza-id.  These are x2_corrlog_record() and x2_corrlog_set_info() for
 * a stanza-id.
 */
void x2_corrlog_record_sid(X2CorrLog *log, const char *peer,
                           const char *stanza_id, const char *sender);
void x2_corrlog_set_info_sid(X2CorrLog *log, const char *peer,
                             const char *stanza_id, const char *who,
                             const char *text);

/**
 * Lookups of the target of a reference.  In a room (@a room) only the
 * stanza-id key space is searched, in 1:1 the peer's own ids first, then
 * the stanza-ids (the archive of our own server stamps them).
 */
X2CorrVerdict x2_corrlog_check_ref(const X2CorrLog *log, const char *peer,
                                   gboolean room, const char *id,
                                   const char *sender);

/** Checks a correction of @a id sent by @a sender in conversation @a peer. */
X2CorrVerdict x2_corrlog_check(const X2CorrLog *log, const char *peer,
                               const char *id, const char *sender);

/** Sets the id of the last message we sent in @a peer. */
void x2_corrlog_set_last_sent(X2CorrLog *log, const char *peer,
                              const char *id);

/** @return The id, owned by the log, or NULL if we sent nothing there. */
const char *x2_corrlog_last_sent(const X2CorrLog *log, const char *peer);

/** Display data of a logged message (see x2_corrlog_info()). */
typedef struct {
	const char *who;   /* author as shown, or NULL; owned by the log */
	const char *text;  /* the text (an excerpt), or NULL; owned by the log */
} X2CorrInfo;

/**
 * Remembers who (display name) wrote message @a id and its text, for quoting
 * it in a notice or a reply.  Independent of x2_corrlog_record() (it is not
 * an author check) and bounded separately; the first entry of an id stands.
 * @a who and @a text may be NULL.
 */
void x2_corrlog_set_info(X2CorrLog *log, const char *peer, const char *id,
                         const char *who, const char *text);

/** Fills @a out and returns TRUE if info for @a id is known. */
gboolean x2_corrlog_info(const X2CorrLog *log, const char *peer,
                         const char *id, X2CorrInfo *out);

/** x2_corrlog_info() for the target of a reference, see x2_corrlog_check_ref(). */
gboolean x2_corrlog_info_ref(const X2CorrLog *log, const char *peer,
                             gboolean room, const char *id, X2CorrInfo *out);

#endif /* XMPP2_CORE_CORRLOG_H_ */
