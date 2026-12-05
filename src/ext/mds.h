/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file mds.h XEP-0490 Message Displayed Synchronization, outgoing half
 *
 * Helper of the markers module (ARCHITECTURE 7.10): it owns the state and
 * the publication, markers.c calls it from its hooks and from the
 * conversation-updated handler.  There is no registry entry of its own.
 */
#ifndef XMPP2_EXT_MDS_H_
#define XMPP2_EXT_MDS_H_

#include <glib.h>
#include "xmlnode.h"

#include "jabber.h"
#include "ext/msgctx.h"

/** Account option: publish what we read to our other devices. */
#define X2_PREF_MDS "xmpp2_mds_sync"

/** Publish at most once per this many seconds per conversation. */
#define X2_MDS_THROTTLE_SEC 5

typedef struct _X2Mds X2Mds;

X2Mds *x2_mds_new(void);
void x2_mds_free(X2Mds *mds);

/** Appends the account option X2_PREF_MDS. */
void x2_mds_account_options(GList **opts);

/**
 * disco#info of our own account: publication needs PEP with publish-options
 * (XEP-0060 7.1.5).  Ignores every other source.
 */
void x2_mds_server_info(JabberStream *js, const char *from, xmlnode *query);

/**
 * Remembers the newest displayable message of a conversation: needs a body,
 * a trusted stanza-id (ARCHITECTURE 7.3) and a conversation that is not a MUC
 * private message.  Called for every inbound message.
 */
void x2_mds_note(JabberStream *js, const X2Msg *m);

/**
 * The user looked at the conversation @a name (IM or chat): publish the
 * newest remembered stanza-id unless it was published already, the option is
 * off, the server cannot do it or the conversation was published less than
 * X2_MDS_THROTTLE_SEC ago.
 */
void x2_mds_focused(JabberStream *js, const char *name);

/** The module state of a stream (lives in the markers module's private data). */
X2Mds *x2_markers_mds(JabberStream *js);

#endif /* XMPP2_EXT_MDS_H_ */
