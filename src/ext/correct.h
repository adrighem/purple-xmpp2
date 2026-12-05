/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file correct.h XEP-0308 Last Message Correction (libpurple glue)
 *
 * correct.c: registry entry, inbound check and marking, outbound hook.
 * correct_cmd.c: the /correct command.  The pure logic is in
 * core/replace_parse.c and core/corrlog.c.
 */
#ifndef XMPP2_EXT_CORRECT_H_
#define XMPP2_EXT_CORRECT_H_

#include <glib.h>

#include "core/corrlog.h"
#include "ext/ext.h"

/** Registry entry, listed in the table in ext.c. */
extern const X2Ext x2_ext_correct;

/** Message ids remembered per stream for the sender check. */
#define X2_CORRECT_LOG_SIZE 2048

/** Per-stream state of the module (priv slot). */
typedef struct {
	X2CorrLog *log;
	/* id the next outgoing message with a body corrects, set only while
	 * the /correct command sends its text */
	char *pending;
} X2CorrectState;

X2CorrectState *x2_correct_state(JabberStream *js);

/**
 * Identity of the author of @a m for every check of "was this written by the
 * same person" (corrections, retractions, reactions): the bare JID in 1:1;
 * in a room the XEP-0421 occupant-id ("occ:ID") when the message carries one
 * and the room advertises urn:xmpp:occupant-id:0 (a room that does not
 * advertise it does not strip forged ids), else the full JID room/nick.  The
 * occupant-id survives a nick change, the full JID does not.
 *
 * @return A newly allocated string, or NULL for a message without sender.
 */
char *x2_correct_sender(JabberStream *js, const X2Msg *m);

/** Registers and unregisters the /correct command. */
void x2_correct_cmd_register(void);
void x2_correct_cmd_unregister(void);

#endif /* XMPP2_EXT_CORRECT_H_ */
