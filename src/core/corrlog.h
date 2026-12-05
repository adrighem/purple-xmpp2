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

/** Keeps at most @a capacity message ids, the oldest are forgotten first. */
X2CorrLog *x2_corrlog_new(guint capacity);
void x2_corrlog_free(X2CorrLog *log);

/** Remembers that @a sender wrote message @a id in conversation @a peer. */
void x2_corrlog_record(X2CorrLog *log, const char *peer, const char *id,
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

#endif /* XMPP2_CORE_CORRLOG_H_ */
