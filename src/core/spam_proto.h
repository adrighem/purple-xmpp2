/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file spam_proto.h XEP-0377 spam report inside a XEP-0191 block (pure)
 *
 * Only <glib.h> and libpurple's xmlnode.h are used, so this file is unit
 * tested without a running libpurple core.
 */
#ifndef XMPP2_CORE_SPAM_PROTO_H_
#define XMPP2_CORE_SPAM_PROTO_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_BLOCKING "urn:xmpp:blocking"
#define X2_NS_REPORTING "urn:xmpp:reporting:1"
#define X2_REPORT_SPAM "urn:xmpp:reporting:spam"

/**
 * Builds <block xmlns='urn:xmpp:blocking'><item jid=JID/></block>.  With
 * @a report the item carries <report xmlns='urn:xmpp:reporting:1'
 * reason='urn:xmpp:reporting:spam'/>, plus a copy of the reported message's
 * <stanza-id/> when both @a archive and @a stanza_id are given (XEP-0377 6).
 *
 * @param jid        Bare JID to block.
 * @param report     Add the spam report.
 * @param archive    JID that stamped @a stanza_id, or NULL.
 * @param stanza_id  Trusted stanza-id of the last message from @a jid, or NULL.
 * @return A newly allocated <block/>, free with xmlnode_free(), or NULL if
 *         @a jid is NULL or empty.
 */
xmlnode *x2_spam_block_new(const char *jid, gboolean report,
                           const char *archive, const char *stanza_id);

#endif /* XMPP2_CORE_SPAM_PROTO_H_ */
