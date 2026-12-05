/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/msg_order.c. */
#include <glib.h>

#include "x2test.h"

#include "msg_order.h"

static xmlnode *
parse(const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);

	g_assert_nonnull(n);
	return n;
}

static void
test_keeps_order(void)
{
	xmlnode *r = parse("<message xmlns='jabber:client'><reactions "
	                   "xmlns='urn:xmpp:reactions:0' id='m1'><reaction>x"
	                   "</reaction></reactions></message>");
	xmlnode *t = parse("<message xmlns='jabber:client'><retract "
	                   "xmlns='urn:xmpp:message-retract:1' id='m1'/></message>");
	xmlnode *c = parse("<message xmlns='jabber:client'><active "
	                   "xmlns='http://jabber.org/protocol/chatstates'/>"
	                   "</message>");

	g_assert_true(x2_msg_keeps_order(r));
	g_assert_true(x2_msg_keeps_order(t));
	g_assert_false(x2_msg_keeps_order(c));
	xmlnode_free(r);
	xmlnode_free(t);
	xmlnode_free(c);
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/msg_order/keeps-order", test_keeps_order);
	return g_test_run();
}
