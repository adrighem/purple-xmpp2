/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file pep_publish.h PEP <publish-options/> builder (XEP-0060 7.1.5, pure logic)
 *
 * Shared by the bookmarks (XEP-0402) and MDS (XEP-0490) publications.  Only
 * <glib.h> and libpurple's xmlnode.h are used.
 */
#ifndef XMPP2_CORE_PEP_PUBLISH_H_
#define XMPP2_CORE_PEP_PUBLISH_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_PUBSUB_PUBLISH_OPTIONS \
	"http://jabber.org/protocol/pubsub#publish-options"

/**
 * Builds <publish-options><x xmlns='jabber:x:data' type='submit'/> with the
 * hidden FORM_TYPE field followed by one field per pair.
 *
 * @param pairs  NULL terminated array of alternating variable names and
 *               values.  A variable without a value ends the list.
 * @return A newly allocated <publish-options/>, free with xmlnode_free().
 */
xmlnode *x2_pep_publish_options_new(const char *const *pairs);

/** Pairs for a private, unbounded, persistent node (XEP-0402 and XEP-0490
 *  require exactly these): persist_items, max_items=max,
 *  send_last_published_item=never, access_model=whitelist. */
extern const char *const x2_pep_pairs_persistent[];

#endif /* XMPP2_CORE_PEP_PUBLISH_H_ */
