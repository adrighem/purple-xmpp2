/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/selfping.c: XEP-0410 answer classification and timing. */
#include <glib.h>

#include "x2test.h"

#include "selfping.h"

#define OCC "room@conf.example.org/me"

static X2SelfpingVerdict
judge(const char *from, gboolean err, const char *cond)
{
	return x2_selfping_classify(OCC, from, err, cond);
}

static void
test_result(void)
{
	g_assert_cmpint(judge(OCC, FALSE, NULL), ==, X2_SELFPING_JOINED);
	/* the room part is case insensitive, the nick is not */
	g_assert_cmpint(judge("ROOM@conf.example.org/me", FALSE, NULL), ==,
	                X2_SELFPING_JOINED);
	g_assert_cmpint(judge("room@conf.example.org/ME", FALSE, NULL), ==,
	                X2_SELFPING_IGNORE);
}

static void
test_still_joined_errors(void)
{
	g_assert_cmpint(judge(OCC, TRUE, "service-unavailable"), ==,
	                X2_SELFPING_JOINED);
	g_assert_cmpint(judge(OCC, TRUE, "feature-not-implemented"), ==,
	                X2_SELFPING_JOINED);
}

static void
test_lost_errors(void)
{
	g_assert_cmpint(judge(OCC, TRUE, "not-acceptable"), ==,
	                X2_SELFPING_LOST);
	g_assert_cmpint(judge(OCC, TRUE, "item-not-found"), ==,
	                X2_SELFPING_LOST);
}

static void
test_retry_errors(void)
{
	g_assert_cmpint(judge(OCC, TRUE, "remote-server-not-found"), ==,
	                X2_SELFPING_RETRY);
	g_assert_cmpint(judge(OCC, TRUE, "remote-server-timeout"), ==,
	                X2_SELFPING_RETRY);
	g_assert_cmpint(judge(OCC, TRUE, "forbidden"), ==, X2_SELFPING_RETRY);
	g_assert_cmpint(judge(OCC, TRUE, NULL), ==, X2_SELFPING_RETRY);
}

static void
test_other_entity(void)
{
	/* an error from the room or its service: we are not in */
	g_assert_cmpint(judge("room@conf.example.org", TRUE, "not-acceptable"),
	                ==, X2_SELFPING_LOST);
	g_assert_cmpint(judge("conf.example.org", TRUE, "item-not-found"), ==,
	                X2_SELFPING_LOST);
	g_assert_cmpint(judge("conf.example.org", TRUE, NULL), ==,
	                X2_SELFPING_LOST);
	/* a result from there says nothing */
	g_assert_cmpint(judge("room@conf.example.org", FALSE, NULL), ==,
	                X2_SELFPING_IGNORE);
}

static void
test_strangers(void)
{
	g_assert_cmpint(judge(NULL, TRUE, "not-acceptable"), ==,
	                X2_SELFPING_IGNORE);
	/* another occupant, another room, another service, a user */
	g_assert_cmpint(judge("room@conf.example.org/mallory", TRUE,
	                      "not-acceptable"), ==, X2_SELFPING_IGNORE);
	g_assert_cmpint(judge("other@conf.example.org", TRUE, "not-acceptable"),
	                ==, X2_SELFPING_IGNORE);
	g_assert_cmpint(judge("evil.example.net", TRUE, "not-acceptable"), ==,
	                X2_SELFPING_IGNORE);
	g_assert_cmpint(judge("room@evil.example.net/me", FALSE, NULL), ==,
	                X2_SELFPING_IGNORE);
	g_assert_cmpint(judge("mallory@conf.example.org", TRUE,
	                      "not-acceptable"), ==, X2_SELFPING_IGNORE);
	g_assert_cmpint(judge("conf.example.org.evil.net", TRUE,
	                      "not-acceptable"), ==, X2_SELFPING_IGNORE);
}

static void
check_condition(const char *xml, const char *expected)
{
	xmlnode *n = xmlnode_from_str(xml, -1);
	char *c;

	g_assert_nonnull(n);
	c = x2_selfping_error_condition(n);
	g_assert_cmpstr(c, ==, expected);
	g_free(c);
	xmlnode_free(n);
}

static void
test_condition(void)
{
	check_condition("<iq type='error'><error type='cancel'>"
	                "<not-acceptable xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/>"
	                "</error></iq>", "not-acceptable");
	/* the text and foreign children do not count */
	check_condition("<iq type='error'><error type='cancel'>"
	                "<x xmlns='urn:other'/>"
	                "<text xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'>t</text>"
	                "<item-not-found xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/>"
	                "</error></iq>", "item-not-found");
	/* wrong namespace, no condition, no error */
	check_condition("<iq type='error'><error><not-acceptable xmlns='urn:x'/>"
	                "</error></iq>", NULL);
	check_condition("<iq type='error'><error/></iq>", NULL);
	check_condition("<iq type='result'/>", NULL);
}

static void
test_due(void)
{
	/* seen 10 ago, interval 10: due; 9 ago: not */
	g_assert_true(x2_selfping_due(100, 90, 0, 10));
	g_assert_false(x2_selfping_due(100, 91, 0, 10));
	/* a recent ping postpones the next one, a recent stanza as well */
	g_assert_false(x2_selfping_due(100, 50, 95, 10));
	g_assert_true(x2_selfping_due(100, 50, 90, 10));
	g_assert_false(x2_selfping_due(100, 99, 50, 10));
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/selfping/result", test_result);
	g_test_add_func("/selfping/still-joined-errors",
	                test_still_joined_errors);
	g_test_add_func("/selfping/lost-errors", test_lost_errors);
	g_test_add_func("/selfping/retry-errors", test_retry_errors);
	g_test_add_func("/selfping/other-entity", test_other_entity);
	g_test_add_func("/selfping/strangers", test_strangers);
	g_test_add_func("/selfping/condition", test_condition);
	g_test_add_func("/selfping/due", test_due);
	return g_test_run();
}
