/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file selfping.h XEP-0410 MUC Self-Ping decisions (pure logic)
 *
 * Which answer to a ping of our own occupant JID means "still joined",
 * "dropped from the room" or "cannot tell", and when a room is due for a
 * ping.  Only <glib.h> and libpurple's xmlnode.h are used, so this is unit
 * tested without a connection.
 */
#ifndef XMPP2_CORE_SELFPING_H_
#define XMPP2_CORE_SELFPING_H_

#include <glib.h>
#include "xmlnode.h"

typedef enum {
	/* not an answer we can trust or use: take no action at all */
	X2_SELFPING_IGNORE,
	/* still an occupant */
	X2_SELFPING_JOINED,
	/* the room does not know us any more: rejoin */
	X2_SELFPING_LOST,
	/* inconclusive (remote server trouble, odd error): ask again later */
	X2_SELFPING_RETRY
} X2SelfpingVerdict;

/**
 * Judges the answer to a ping sent to @a occupant (room@service/nick),
 * per XEP-0410 section 3.
 *
 * @param occupant   Our occupant JID, the "to" of the ping.
 * @param from       The "from" of the answer (NULL if absent).
 * @param is_error   TRUE for type='error', FALSE for type='result'.
 * @param condition  The stanza error condition ("not-acceptable"), NULL for
 *                   a result or an error without a recognizable condition.
 *
 * A result from the occupant JID is JOINED.  An error from the occupant
 * JID is JOINED for service-unavailable and feature-not-implemented (the
 * room cannot answer pings but accepted the stanza, so we are in), LOST for
 * not-acceptable and item-not-found, RETRY for anything else (including
 * remote-server-not-found and remote-server-timeout).  An error from the
 * room's bare JID or its service domain, a different entity than the one
 * pinged, is LOST.  Answers from any other entity are IGNORE: a stranger
 * must not be able to make us rejoin.
 */
X2SelfpingVerdict x2_selfping_classify(const char *occupant, const char *from,
                                       gboolean is_error,
                                       const char *condition);

/**
 * The stanza error condition of an error IQ: the name of the first child of
 * <error/> in the urn:ietf:params:xml:ns:xmpp-stanzas namespace.
 *
 * @return A newly allocated string, or NULL.
 */
char *x2_selfping_error_condition(const xmlnode *iq);

/**
 * Whether a room is due for a self-ping: nothing was heard from it for
 * @a interval since the later of the last stanza (@a seen) and the last ping
 * (@a pinged, 0 for none).  All values in the same unit.
 */
gboolean x2_selfping_due(gint64 now, gint64 seen, gint64 pinged,
                         gint64 interval);

#endif /* XMPP2_CORE_SELFPING_H_ */
