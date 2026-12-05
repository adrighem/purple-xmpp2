/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file reactlog.h The reaction set of each sender per message (XEP-0444)
 *
 * Every reactions message carries the complete set of its sender and
 * replaces the earlier one.  A bounded log remembers the newest set per
 * (conversation, message, sender), so a repeat is not shown again and a
 * delayed older set (archive catch-up) does not undo a newer one.  Pure
 * logic, no libpurple.
 */
#ifndef XMPP2_CORE_REACTLOG_H_
#define XMPP2_CORE_REACTLOG_H_

#include <glib.h>

typedef struct _X2ReactLog X2ReactLog;

typedef enum {
	X2_REACT_NEW,    /* the set changed (or is not known yet): show it */
	X2_REACT_SAME,   /* the set the sender already had: stay silent */
	X2_REACT_STALE   /* older than what we have accepted: ignore */
} X2ReactVerdict;

/** Keeps at most @a capacity entries, the oldest are forgotten first. */
X2ReactLog *x2_reactlog_new(guint capacity);
void x2_reactlog_free(X2ReactLog *log);

/**
 * Offers a set and remembers it unless it is stale.
 *
 * @param peer    Conversation key.
 * @param target  Reference id of the message reacted to.
 * @param sender  Identity of the sender (see x2_replace_sender()).
 * @param ts      Time of the reaction (delay stamp or now); a set older than
 *                the remembered one is stale.
 * @param set     The canonical set (x2_reactions_canonical()), "" if empty.
 * @return NEW also for an empty set of an unknown sender, which says that
 *         reactions were taken back.
 */
X2ReactVerdict x2_reactlog_update(X2ReactLog *log, const char *peer,
                                  const char *target, const char *sender,
                                  gint64 ts, const char *set);

#endif /* XMPP2_CORE_REACTLOG_H_ */
