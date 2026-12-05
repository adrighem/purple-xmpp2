/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msg_order.h Which messages must keep their place in the archive order
 *
 * The catch-up (MAM) queues live messages and shows them after the history.
 * Bodyless stanzas are normally not history and pass at once, but some of
 * them refer to a message that may still be in the queue.  This predicate is
 * the one place that knows which, so mam does not depend on the extensions
 * that handle them (ARCHITECTURE 6, 7.13).  Only <glib.h> and libpurple's
 * xmlnode.h are used.
 */
#ifndef XMPP2_CORE_MSG_ORDER_H_
#define XMPP2_CORE_MSG_ORDER_H_

#include <glib.h>
#include "xmlnode.h"

/**
 * Whether a message without body must be handled in archive order: it
 * carries a valid reaction or a retraction (also as moderation).
 *
 * @param message  The <message/> stanza.
 * @return TRUE if it must wait behind earlier queued messages.
 */
gboolean x2_msg_keeps_order(const xmlnode *message);

#endif /* XMPP2_CORE_MSG_ORDER_H_ */
