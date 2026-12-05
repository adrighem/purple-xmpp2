/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/fallback.c (XEP-0428). */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "fallback.h"

#define REPLY "urn:xmpp:reply:0"
#define FB(for_ns, inner) \
	"<fallback xmlns='urn:xmpp:fallback:0' for='" for_ns "'>" inner "</fallback>"
#define MSG(body, extra) \
	"<message xmlns='jabber:client' type='chat'><body>" body "</body>" extra \
	"</message>"

static xmlnode *
parse(const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);

	g_assert_nonnull(n);
	return n;
}

static char *
body_of(xmlnode *m)
{
	xmlnode *b = xmlnode_get_child(m, "body");

	return b ? xmlnode_get_data(b) : NULL;
}

/* strips and checks the result: remaining text and removed text */
static void
check(const char *xml, gboolean want, const char *kept, const char *cut)
{
	xmlnode *m = parse(xml);
	char *removed = NULL, *body;

	g_assert_cmpint(x2_fallback_strip(m, REPLY, &removed), ==, want);
	body = body_of(m);
	if (want) {
		/* an emptied body has no data node at all */
		g_assert_cmpstr(body ? body : "", ==, kept);
		g_assert_cmpstr(removed, ==, cut);
	} else {
		g_assert_null(removed);
	}
	g_free(body);
	g_free(removed);
	xmlnode_free(m);
}

static void
test_range(void)
{
	check(MSG("> Anna: hi\nGreat", FB(REPLY, "<body start='0' end='11'/>")),
	      TRUE, "Great", "> Anna: hi\n");
}

static void
test_end_exclusive_start_inclusive(void)
{
	check(MSG("abcdef", FB(REPLY, "<body start='1' end='3'/>")),
	      TRUE, "adef", "bc");
}

static void
test_whole_body_without_range(void)
{
	check(MSG("all of it", FB(REPLY, "<body/>")), TRUE, "", "all of it");
}

static void
test_whole_body_without_children(void)
{
	check(MSG("all of it", FB(REPLY, "")), TRUE, "", "all of it");
}

static void
test_missing_start_or_end(void)
{
	check(MSG("abcdef", FB(REPLY, "<body end='2'/>")), TRUE, "cdef", "ab");
	check(MSG("abcdef", FB(REPLY, "<body start='4'/>")), TRUE, "abcd", "ef");
}

static void
test_utf8_code_points(void)
{
	/* 4-byte emoji, 2-byte e-acute, 3-byte euro: one code point each */
	check(MSG("\xF0\x9F\x91\x8D\xC3\xA9\xE2\x82\xACxyz",
	          FB(REPLY, "<body start='0' end='3'/>")),
	      TRUE, "xyz", "\xF0\x9F\x91\x8D\xC3\xA9\xE2\x82\xAC");
	check(MSG("a\xF0\x9F\x91\x8D" "b", FB(REPLY, "<body start='1' end='2'/>")),
	      TRUE, "ab", "\xF0\x9F\x91\x8D");
}

static void
test_combining_marks_count_separately(void)
{
	/* "e" + U+0301 is two code points: cutting one leaves the mark */
	check(MSG("e\xCC\x81x", FB(REPLY, "<body start='0' end='1'/>")),
	      TRUE, "\xCC\x81x", "e");
}

static void
test_multiple_and_overlapping_ranges(void)
{
	check(MSG("0123456789",
	          FB(REPLY, "<body start='0' end='3'/><body start='2' end='5'/>"
	                    "<body start='8' end='9'/>")),
	      TRUE, "5679", "012348");
	check(MSG("0123456789",
	          FB(REPLY, "<body start='0' end='2'/>")
	          FB(REPLY, "<body start='6' end='8'/>")),
	      TRUE, "234589", "0167");
}

/* Marking is linear in the body, not in ranges times body: a stanza of many
 * overlapping ranges over a long body must not cost gigabytes of memset */
static void
test_many_overlapping_ranges_linear(void)
{
	enum { BODY = 400000, RANGES = 200000 };
	GString *xml = g_string_new("<message xmlns='jabber:client' type='chat'>"
	                            "<body>");
	xmlnode *m;
	GTimer *t = g_timer_new();
	char *removed = NULL, *body;
	guint i;

	for (i = 0; i < BODY; i++)
		g_string_append_c(xml, 'a' + (char)(i % 26));
	g_string_append(xml, "</body><fallback xmlns='urn:xmpp:fallback:0' "
	                     "for='" REPLY "'>");
	for (i = 0; i < RANGES; i++)
		/* all but the last code point, from ever later starts */
		g_string_append_printf(xml, "<body start='%u' end='%u'/>",
		                       i % 7, BODY - 1);
	g_string_append(xml, "</fallback></message>");
	m = parse(xml->str);
	g_timer_start(t);
	g_assert_true(x2_fallback_strip(m, REPLY, &removed));
	g_assert_cmpfloat(g_timer_elapsed(t, NULL), <, 0.25);
	body = body_of(m);
	/* every seventh range starts at 0: all but the last code point went */
	g_assert_cmpuint(strlen(body), ==, 1);
	g_assert_cmpuint(strlen(removed), ==, BODY - 1);
	g_free(body);
	g_free(removed);
	g_timer_destroy(t);
	xmlnode_free(m);
	g_string_free(xml, TRUE);
}

static void
test_invalid_ranges_ignored(void)
{
	check(MSG("abc", FB(REPLY, "<body start='2' end='1'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='0' end='4'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='4' end='5'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='-1' end='2'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='x' end='2'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='' end='2'/>")), FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='0' end='99999999999999999999'/>")),
	      FALSE, NULL, NULL);
	check(MSG("abc", FB(REPLY, "<body start='+1' end='2'/>")), FALSE, NULL, NULL);
}

static void
test_invalid_range_does_not_block_valid_one(void)
{
	check(MSG("abcdef", FB(REPLY, "<body start='4' end='1'/>"
	                             "<body start='0' end='2'/>")),
	      TRUE, "cdef", "ab");
}

static void
test_other_extension_and_namespace_ignored(void)
{
	check(MSG("abc", FB("urn:xmpp:message-retract:1", "<body/>")),
	      FALSE, NULL, NULL);
	check(MSG("abc", "<fallback xmlns='urn:other' for='" REPLY "'><body/>"
	                 "</fallback>"), FALSE, NULL, NULL);
	check(MSG("abc", "<fallback xmlns='urn:xmpp:fallback:0'><body/></fallback>"),
	      FALSE, NULL, NULL);
}

static void
test_no_or_empty_body(void)
{
	xmlnode *m = parse("<message xmlns='jabber:client'>" FB(REPLY, "")
	                   "</message>");

	g_assert_false(x2_fallback_strip(m, REPLY, NULL));
	xmlnode_free(m);
	check(MSG("", FB(REPLY, "")), FALSE, NULL, NULL);
}

#define HTML "<html xmlns='http://jabber.org/protocol/xhtml-im'>" \
	"<body xmlns='http://www.w3.org/1999/xhtml'>hi</body></html>"

static void
test_xhtml_dropped_only_when_stripped(void)
{
	xmlnode *m = parse(MSG("hi", HTML FB(REPLY, "<body start='0' end='1'/>")));

	g_assert_true(x2_fallback_strip(m, REPLY, NULL));
	g_assert_null(xmlnode_get_child_with_namespace(m, "html",
	              "http://jabber.org/protocol/xhtml-im"));
	xmlnode_free(m);

	m = parse(MSG("hi", HTML FB(REPLY, "<body start='5' end='6'/>")));
	g_assert_false(x2_fallback_strip(m, REPLY, NULL));
	g_assert_nonnull(xmlnode_get_child_with_namespace(m, "html",
	                 "http://jabber.org/protocol/xhtml-im"));
	xmlnode_free(m);
}

static void
test_body_namespace_kept(void)
{
	xmlnode *m = parse(MSG("abc", FB(REPLY, "<body start='0' end='1'/>")));

	g_assert_true(x2_fallback_strip(m, REPLY, NULL));
	g_assert_cmpstr(xmlnode_get_namespace(xmlnode_get_child(m, "body")), ==,
	                "jabber:client");
	xmlnode_free(m);
}

static void
test_cut(void)
{
	char *s;

	s = x2_fallback_cut("hello", 1, 3);
	g_assert_cmpstr(s, ==, "hlo");
	g_free(s);
	s = x2_fallback_cut("hello", 0, 5);
	g_assert_cmpstr(s, ==, "");
	g_free(s);
	s = x2_fallback_cut("hello", 5, 5);
	g_assert_cmpstr(s, ==, "hello");
	g_free(s);
	g_assert_null(x2_fallback_cut("hello", 3, 2));
	g_assert_null(x2_fallback_cut("hello", 0, 6));
	/* not UTF-8: refused */
	g_assert_null(x2_fallback_cut("ab\xFF" "cd", 0, 1));
	g_assert_null(x2_fallback_cut("\xC3", 0, 0));
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/fallback/range", test_range);
	g_test_add_func("/fallback/end-exclusive", test_end_exclusive_start_inclusive);
	g_test_add_func("/fallback/whole-no-range", test_whole_body_without_range);
	g_test_add_func("/fallback/whole-no-children", test_whole_body_without_children);
	g_test_add_func("/fallback/missing-start-end", test_missing_start_or_end);
	g_test_add_func("/fallback/utf8", test_utf8_code_points);
	g_test_add_func("/fallback/combining", test_combining_marks_count_separately);
	g_test_add_func("/fallback/multiple", test_multiple_and_overlapping_ranges);
	g_test_add_func("/fallback/many-overlapping",
	                test_many_overlapping_ranges_linear);
	g_test_add_func("/fallback/invalid", test_invalid_ranges_ignored);
	g_test_add_func("/fallback/invalid-and-valid",
	                test_invalid_range_does_not_block_valid_one);
	g_test_add_func("/fallback/other-extension",
	                test_other_extension_and_namespace_ignored);
	g_test_add_func("/fallback/no-body", test_no_or_empty_body);
	g_test_add_func("/fallback/xhtml", test_xhtml_dropped_only_when_stripped);
	g_test_add_func("/fallback/body-ns", test_body_namespace_kept);
	g_test_add_func("/fallback/cut", test_cut);
	return g_test_run();
}
