/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file mds_proto.h XEP-0490 Message Displayed Synchronization (pure logic)
 *
 * Builds the PEP publication that tells our other devices which message of a
 * conversation we have displayed.  Only <glib.h> and libpurple's xmlnode.h
 * are used, so this file is unit tested without a running libpurple core.
 */
#ifndef XMPP2_CORE_MDS_PROTO_H_
#define XMPP2_CORE_MDS_PROTO_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_MDS_DISPLAYED "urn:xmpp:mds:displayed:0"
#define X2_NS_PUBSUB "http://jabber.org/protocol/pubsub"
#define X2_NS_PUBSUB_PUBLISH_OPTIONS \
	"http://jabber.org/protocol/pubsub#publish-options"

/**
 * Builds the <pubsub/> payload of the publication IQ (XEP-0490 4.2): one
 * item in node urn:xmpp:mds:displayed:0, with the publish-options the XEP
 * requires (persist_items, max_items=max, send_last_published_item=never,
 * access_model=whitelist).
 *
 * @param conversation  Bare JID of the contact or room: the item id.
 * @param archive       JID that stamped the stanza-id: our own bare JID for
 *                      1:1 chats, the room JID for groupchat.
 * @param stanza_id     Stanza-id of the newest displayed message.
 * @return A newly allocated <pubsub/>, free with xmlnode_free(), or NULL if
 *         an argument is NULL or empty.
 */
xmlnode *x2_mds_publish_new(const char *conversation, const char *archive,
                            const char *stanza_id);

#endif /* XMPP2_CORE_MDS_PROTO_H_ */
