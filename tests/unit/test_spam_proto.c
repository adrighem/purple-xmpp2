/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/spam_proto.c: XEP-0191 block with XEP-0377 report. */
#include <glib.h>

#include "x2test.h"

#include "spam_proto.h"

static void
test_plain_block(void)
{
	xmlnode *b = x2_spam_block_new("spammer@x.org", FALSE, "me@y", "sid1");
	xmlnode *item = xmlnode_get_child(b, "item");

	g_assert_cmpstr(xmlnode_get_namespace(b), ==, "urn:xmpp:blocking");
	g_assert_cmpstr(xmlnode_get_attrib(item, "jid"), ==, "spammer@x.org");
	g_assert_null(xmlnode_get_child(item, "report"));
	xmlnode_free(b);
}

static void
test_report_with_stanza_id(void)
{
	xmlnode *b = x2_spam_block_new("spammer@x.org", TRUE, "me@y", "sid1");
	xmlnode *rep = xmlnode_get_child(xmlnode_get_child(b, "item"), "report");
	xmlnode *sid;

	g_assert_nonnull(rep);
	g_assert_cmpstr(xmlnode_get_namespace(rep), ==, "urn:xmpp:reporting:1");
	g_assert_cmpstr(xmlnode_get_attrib(rep, "reason"), ==,
	                "urn:xmpp:reporting:spam");
	sid = xmlnode_get_child(rep, "stanza-id");
	g_assert_nonnull(sid);
	g_assert_cmpstr(xmlnode_get_namespace(sid), ==, "urn:xmpp:sid:0");
	g_assert_cmpstr(xmlnode_get_attrib(sid, "by"), ==, "me@y");
	g_assert_cmpstr(xmlnode_get_attrib(sid, "id"), ==, "sid1");
	xmlnode_free(b);
}

static void
test_report_without_stanza_id(void)
{
	xmlnode *b = x2_spam_block_new("spammer@x.org", TRUE, NULL, NULL);
	xmlnode *rep = xmlnode_get_child(xmlnode_get_child(b, "item"), "report");

	g_assert_nonnull(rep);
	g_assert_null(xmlnode_get_child(rep, "stanza-id"));
	xmlnode_free(b);

	/* half a stanza-id is no stanza-id */
	b = x2_spam_block_new("spammer@x.org", TRUE, "me@y", NULL);
	rep = xmlnode_get_child(xmlnode_get_child(b, "item"), "report");
	g_assert_null(xmlnode_get_child(rep, "stanza-id"));
	xmlnode_free(b);
}

static void
test_rejects_empty_jid(void)
{
	g_assert_null(x2_spam_block_new(NULL, TRUE, NULL, NULL));
	g_assert_null(x2_spam_block_new("", TRUE, NULL, NULL));
}

/* A private message conversation is named room@service/nick: its bare JID
 * is the room, and blocking it blocks the whole room. Our own JID is no
 * target either. */
static void
test_target_ok(void)
{
	const char *const refused[] = { "room@muc.x.org", "muc.x.org",
	                                "other@muc.x.org", NULL };

	g_assert_true(x2_spam_target_ok("spammer@x.org", "me@y.org", refused));
	g_assert_true(x2_spam_target_ok("spammer@x.org", NULL, NULL));
	g_assert_false(x2_spam_target_ok("room@muc.x.org", "me@y.org", refused));
	g_assert_false(x2_spam_target_ok("ROOM@muc.x.org", "me@y.org", refused));
	g_assert_false(x2_spam_target_ok("muc.x.org", "me@y.org", refused));
	g_assert_false(x2_spam_target_ok("me@y.org", "me@y.org", refused));
	g_assert_false(x2_spam_target_ok("ME@y.org", "me@y.org", NULL));
	g_assert_false(x2_spam_target_ok("", "me@y.org", refused));
	g_assert_false(x2_spam_target_ok(NULL, "me@y.org", refused));
	/* a room we are not in is not recognised: only a joined one is known */
	g_assert_true(x2_spam_target_ok("left@muc.x.org", "me@y.org", refused));
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/spam/plain", test_plain_block);
	g_test_add_func("/spam/report_sid", test_report_with_stanza_id);
	g_test_add_func("/spam/report_nosid", test_report_without_stanza_id);
	g_test_add_func("/spam/empty_jid", test_rejects_empty_jid);
	g_test_add_func("/spam/target_ok", test_target_ok);
	return g_test_run();
}
