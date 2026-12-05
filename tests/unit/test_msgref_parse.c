/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/msgref_parse.c, core/reactlog.c and the info table of
 * core/corrlog.c. */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "corrlog.h"
#include "fallback.h"
#include "msgref_parse.h"
#include "reactlog.h"

#define THUMB "\xF0\x9F\x91\x8D"
#define PARTY "\xF0\x9F\x8E\x89"

static xmlnode *
parse(const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);

	g_assert_nonnull(n);
	return n;
}

/* ---- snippet ---- */

static void
check_snippet(const char *in, guint max, const char *want)
{
	char *s = x2_msgref_snippet(in, max);

	g_assert_cmpstr(s, ==, want);
	g_free(s);
}

static void
test_snippet(void)
{
	check_snippet("hello", 60, "hello");
	check_snippet("  hello \n\t world  ", 60, "hello world");
	check_snippet("line1\nline2\r\nline3", 60, "line1 line2 line3");
	check_snippet("abcdef", 3, "abc\xE2\x80\xA6");
	check_snippet("abc", 3, "abc");
	check_snippet("ab cd", 3, "ab\xE2\x80\xA6");
	check_snippet("", 10, NULL);
	check_snippet(" \n\t ", 10, NULL);
}

/* Names of room occupants go through the same cleaning as quotes */
static void
test_clean_name(void)
{
	char *s;

	s = x2_msgref_clean_name("alice");
	g_assert_cmpstr(s, ==, "alice");
	g_free(s);
	/* bidi overrides and controls cannot reorder or hide the notice */
	s = x2_msgref_clean_name("\xE2\x80\xAE" "evil\xE2\x80\xA9\xE2\x81\xA6" "x\n\r\t y");
	g_assert_cmpstr(s, ==, "evil x y");
	g_free(s);
	s = x2_msgref_clean_name("\xE2\x80\xAE\xE2\x80\xAC");
	g_assert_null(s);
	s = x2_msgref_clean_name("   ");
	g_assert_null(s);
	g_assert_null(x2_msgref_clean_name(NULL));
	g_assert_null(x2_msgref_clean_name("ab\xFF"));
	/* a long nick is cut */
	s = x2_msgref_clean_name("0123456789012345678901234567890123456789"
	                         "0123456789012345678901234567890123456789");
	g_assert_cmpuint(g_utf8_strlen(s, -1), ==, X2_MSGREF_NAME_CP + 1);
	g_assert_true(g_str_has_suffix(s, "\xE2\x80\xA6"));
	g_free(s);
}

static void
test_snippet_utf8(void)
{
	/* cut at code points, never inside a character */
	check_snippet(THUMB THUMB THUMB, 2, THUMB THUMB "\xE2\x80\xA6");
	check_snippet("\xC3\xA9\xC3\xA9\xC3\xA9", 1, "\xC3\xA9\xE2\x80\xA6");
	/* invalid UTF-8: nothing */
	check_snippet("ab\xFF" "cd", 10, NULL);
}

static void
test_snippet_drops_controls_and_bidi(void)
{
	check_snippet("a\x01" "b\x7F" "c", 10, "a b c");
	/* U+202E right-to-left override, U+2066 isolate */
	check_snippet("ab\xE2\x80\xAE" "cd\xE2\x81\xA6" "ef", 10, "abcdef");
}

/* ---- reactions ---- */

static void
test_reaction_valid(void)
{
	g_assert_true(x2_reaction_valid(THUMB));
	/* ZWJ family sequence, 25 bytes */
	g_assert_true(x2_reaction_valid("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91"
	                                "\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7"));
	/* keycap 1 */
	g_assert_true(x2_reaction_valid("1\xEF\xB8\x8F\xE2\x83\xA3"));
	g_assert_false(x2_reaction_valid(NULL));
	g_assert_false(x2_reaction_valid(""));
	g_assert_false(x2_reaction_valid("hello"));
	g_assert_false(x2_reaction_valid("a"));
	g_assert_false(x2_reaction_valid(THUMB " " THUMB));
	g_assert_false(x2_reaction_valid(THUMB "\n"));
	g_assert_false(x2_reaction_valid(THUMB "\x07"));
	g_assert_false(x2_reaction_valid("\xFF"));
	g_assert_false(x2_reaction_valid("\xE2\x80\xAE" THUMB));
}

static void
test_reaction_too_long(void)
{
	char *s = g_strnfill(65, '1');

	g_assert_false(x2_reaction_valid(s));
	s[64] = '\0';
	g_assert_true(x2_reaction_valid(s));
	g_free(s);
}

static void
test_reactions_parse(void)
{
	xmlnode *m = parse("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0' id='m1'>"
		"<reaction>" THUMB "</reaction><reaction>" PARTY "</reaction>"
		"<reaction>" THUMB "</reaction><reaction>bad</reaction>"
		"<reaction/></reactions></message>");
	X2Reactions r;
	char *canon;

	g_assert_true(x2_reactions_parse(m, &r));
	g_assert_cmpstr(r.id, ==, "m1");
	g_assert_cmpuint(r.emojis->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(r.emojis, 0), ==, THUMB);
	g_assert_cmpstr(g_ptr_array_index(r.emojis, 1), ==, PARTY);
	canon = x2_reactions_canonical(&r);
	/* sorted by bytes: U+1F389 before U+1F44D */
	g_assert_cmpstr(canon, ==, PARTY "\n" THUMB);
	g_free(canon);
	x2_reactions_clear(&r);
	xmlnode_free(m);
}

static void
test_reactions_parse_empty_set(void)
{
	xmlnode *m = parse("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0' id='m1'/></message>");
	X2Reactions r;
	char *canon;

	g_assert_true(x2_reactions_parse(m, &r));
	g_assert_cmpuint(r.emojis->len, ==, 0);
	canon = x2_reactions_canonical(&r);
	g_assert_cmpstr(canon, ==, "");
	g_free(canon);
	x2_reactions_clear(&r);
	xmlnode_free(m);
}

static void
test_is_reference(void)
{
	static const char *const yes[] = {
		"<message xmlns='jabber:client'><reactions "
		"xmlns='urn:xmpp:reactions:0' id='m1'/></message>",
		"<message xmlns='jabber:client'><retract "
		"xmlns='urn:xmpp:message-retract:1' id='m1'/></message>",
		"<message xmlns='jabber:client'><apply-to "
		"xmlns='urn:xmpp:fasten:0' id='m1'><retract "
		"xmlns='urn:xmpp:message-retract:0'/></apply-to></message>",
	};
	static const char *const no[] = {
		"<message xmlns='jabber:client'><body>hi</body></message>",
		"<message xmlns='jabber:client'><reactions "
		"xmlns='urn:xmpp:reactions:0'/></message>",
		"<message xmlns='jabber:client'><received "
		"xmlns='urn:xmpp:receipts' id='m1'/></message>",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(yes); i++) {
		xmlnode *m = parse(yes[i]);

		g_assert_true(x2_msgref_is_reference(m));
		xmlnode_free(m);
	}
	for (i = 0; i < G_N_ELEMENTS(no); i++) {
		xmlnode *m = parse(no[i]);

		g_assert_false(x2_msgref_is_reference(m));
		xmlnode_free(m);
	}
}

static void
test_reactions_parse_rejects(void)
{
	X2Reactions r;
	xmlnode *m;
	char *longid = g_strnfill(X2_MSGREF_ID_MAX + 1, 'x');
	char *xml;

	m = parse("<message xmlns='jabber:client'><body>x</body></message>");
	g_assert_false(x2_reactions_parse(m, &r));
	xmlnode_free(m);
	m = parse("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0'/></message>");
	g_assert_false(x2_reactions_parse(m, &r));
	xmlnode_free(m);
	m = parse("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0' id=''/></message>");
	g_assert_false(x2_reactions_parse(m, &r));
	xmlnode_free(m);
	m = parse("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:other' id='m1'/></message>");
	g_assert_false(x2_reactions_parse(m, &r));
	xmlnode_free(m);
	xml = g_strdup_printf("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0' id='%s'/></message>", longid);
	m = parse(xml);
	g_assert_false(x2_reactions_parse(m, &r));
	xmlnode_free(m);
	g_free(xml);
	g_free(longid);
}

static void
test_reactions_parse_capped(void)
{
	GString *xml = g_string_new("<message xmlns='jabber:client'>"
		"<reactions xmlns='urn:xmpp:reactions:0' id='m1'>");
	xmlnode *m;
	X2Reactions r;
	guint i;

	for (i = 0; i < 40; i++)
		g_string_append_printf(xml, "<reaction>%d</reaction>", i);
	g_string_append(xml, "</reactions></message>");
	m = parse(xml->str);
	g_assert_true(x2_reactions_parse(m, &r));
	g_assert_cmpuint(r.emojis->len, ==, X2_REACTIONS_MAX);
	x2_reactions_clear(&r);
	xmlnode_free(m);
	g_string_free(xml, TRUE);
}

static void
test_reactions_build(void)
{
	const char *const set[] = { THUMB, PARTY, NULL };
	xmlnode *m = x2_reactions_new_message("bob@x/r", FALSE, "orig-1", set);
	X2Reactions r;

	g_assert_nonnull(m);
	g_assert_cmpstr(xmlnode_get_attrib(m, "type"), ==, "chat");
	g_assert_cmpstr(xmlnode_get_attrib(m, "to"), ==, "bob@x/r");
	g_assert_nonnull(xmlnode_get_child_with_namespace(m, "store",
	                                                   X2_NS_HINTS));
	g_assert_true(x2_reactions_parse(m, &r));
	g_assert_cmpstr(r.id, ==, "orig-1");
	g_assert_cmpuint(r.emojis->len, ==, 2);
	x2_reactions_clear(&r);
	xmlnode_free(m);

	m = x2_reactions_new_message("room@x", TRUE, "S1", set);
	g_assert_cmpstr(xmlnode_get_attrib(m, "type"), ==, "groupchat");
	g_assert_null(xmlnode_get_child_with_namespace(m, "store", X2_NS_HINTS));
	xmlnode_free(m);
}

static void
test_reactions_build_empty_and_invalid(void)
{
	const char *const none[] = { NULL };
	const char *const bad[] = { THUMB, "oops", NULL };
	xmlnode *m = x2_reactions_new_message("bob@x", FALSE, "o1", none);
	X2Reactions r;

	g_assert_nonnull(m);
	g_assert_true(x2_reactions_parse(m, &r));
	g_assert_cmpuint(r.emojis->len, ==, 0);
	x2_reactions_clear(&r);
	xmlnode_free(m);
	m = x2_reactions_new_message("bob@x", FALSE, "o1", NULL);
	g_assert_nonnull(m);
	xmlnode_free(m);
	g_assert_null(x2_reactions_new_message("bob@x", FALSE, "o1", bad));
}

/* ---- retraction and moderation ---- */

#define RMSG(inner) "<message xmlns='jabber:client'>" inner "</message>"

static void
test_retract_parse(void)
{
	xmlnode *m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1' "
	                        "id='m1'/>"));
	X2Retract t;

	g_assert_true(x2_retract_parse(m, &t));
	g_assert_cmpstr(t.id, ==, "m1");
	g_assert_null(t.reason);
	g_assert_false(t.moderated);
	g_assert_null(t.by);
	x2_retract_clear(&t);
	xmlnode_free(m);
}

static void
test_retract_parse_reason(void)
{
	xmlnode *m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1' "
	                        "id='m1'><reason>wrong person</reason></retract>"));
	X2Retract t;

	g_assert_true(x2_retract_parse(m, &t));
	g_assert_cmpstr(t.reason, ==, "wrong person");
	g_assert_false(t.moderated);
	x2_retract_clear(&t);
	xmlnode_free(m);
}

static void
test_retract_parse_moderated(void)
{
	xmlnode *m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1' "
		"id='S1'><moderated xmlns='urn:xmpp:message-moderate:1' "
		"by='room@muc.x/macbeth'><occupant-id "
		"xmlns='urn:xmpp:occupant-id:0' id='dd72'/></moderated>"
		"<reason>spam</reason></retract>"));
	X2Retract t;

	g_assert_true(x2_retract_parse(m, &t));
	g_assert_cmpstr(t.id, ==, "S1");
	g_assert_true(t.moderated);
	g_assert_cmpstr(t.by, ==, "room@muc.x/macbeth");
	g_assert_cmpstr(t.reason, ==, "spam");
	x2_retract_clear(&t);
	xmlnode_free(m);
}

static void
test_retract_parse_moderated_without_by(void)
{
	xmlnode *m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1' "
		"id='S1'><moderated xmlns='urn:xmpp:message-moderate:1'/></retract>"));
	X2Retract t;

	g_assert_true(x2_retract_parse(m, &t));
	g_assert_true(t.moderated);
	g_assert_null(t.by);
	x2_retract_clear(&t);
	xmlnode_free(m);
}

static void
test_retract_parse_experimental_forms(void)
{
	X2Retract t;
	xmlnode *m = parse(RMSG("<apply-to xmlns='urn:xmpp:fasten:0' id='m1'>"
		"<retract xmlns='urn:xmpp:message-retract:0'/></apply-to>"));

	g_assert_true(x2_retract_parse(m, &t));
	g_assert_cmpstr(t.id, ==, "m1");
	g_assert_false(t.moderated);
	x2_retract_clear(&t);
	xmlnode_free(m);

	m = parse(RMSG("<apply-to xmlns='urn:xmpp:fasten:0' id='S1'>"
		"<moderated xmlns='urn:xmpp:message-moderate:0' by='room@x/mod'>"
		"<retract xmlns='urn:xmpp:message-retract:0'/>"
		"<reason>off topic</reason></moderated></apply-to>"));
	g_assert_true(x2_retract_parse(m, &t));
	g_assert_true(t.moderated);
	g_assert_cmpstr(t.by, ==, "room@x/mod");
	g_assert_cmpstr(t.reason, ==, "off topic");
	x2_retract_clear(&t);
	xmlnode_free(m);

	/* apply-to of something else (XEP-0422 fastening) is not a retraction */
	m = parse(RMSG("<apply-to xmlns='urn:xmpp:fasten:0' id='m1'>"
		"<flag xmlns='urn:x'/></apply-to>"));
	g_assert_false(x2_retract_parse(m, &t));
	xmlnode_free(m);
}

static void
test_retract_parse_rejects(void)
{
	X2Retract t;
	xmlnode *m;

	m = parse(RMSG("<body>x</body>"));
	g_assert_false(x2_retract_parse(m, &t));
	xmlnode_free(m);
	m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1'/>"));
	g_assert_false(x2_retract_parse(m, &t));
	xmlnode_free(m);
	m = parse(RMSG("<retract xmlns='urn:xmpp:message-retract:1' id=''/>"));
	g_assert_false(x2_retract_parse(m, &t));
	xmlnode_free(m);
	m = parse(RMSG("<retract xmlns='urn:other' id='m1'/>"));
	g_assert_false(x2_retract_parse(m, &t));
	xmlnode_free(m);
}

static void
test_retract_build(void)
{
	xmlnode *m = x2_retract_new_message("bob@x/r", FALSE, "orig-1");
	X2Retract t;
	char *removed = NULL;

	g_assert_cmpstr(xmlnode_get_attrib(m, "type"), ==, "chat");
	g_assert_true(x2_retract_parse(m, &t));
	g_assert_cmpstr(t.id, ==, "orig-1");
	g_assert_false(t.moderated);
	x2_retract_clear(&t);
	g_assert_nonnull(xmlnode_get_child_with_namespace(m, "store",
	                                                   X2_NS_HINTS));
	/* the body is a fallback for the retraction: a client that knows it
	 * can strip all of it */
	g_assert_true(x2_fallback_strip(m, X2_NS_RETRACT, &removed));
	g_assert_cmpstr(removed, ==, X2_RETRACT_FALLBACK_BODY);
	g_free(removed);
	xmlnode_free(m);

	m = x2_retract_new_message("room@x", TRUE, "S1");
	g_assert_cmpstr(xmlnode_get_attrib(m, "type"), ==, "groupchat");
	g_assert_null(xmlnode_get_child_with_namespace(m, "store", X2_NS_HINTS));
	xmlnode_free(m);
}

/* ---- replies ---- */

static void
test_reply_parse(void)
{
	xmlnode *m = parse(RMSG("<reply xmlns='urn:xmpp:reply:0' id='m1' "
	                        "to='anna@example.com/laptop'/>"));
	X2Reply r;

	g_assert_true(x2_reply_parse(m, &r));
	g_assert_cmpstr(r.id, ==, "m1");
	g_assert_cmpstr(r.to, ==, "anna@example.com/laptop");
	x2_reply_clear(&r);
	xmlnode_free(m);

	m = parse(RMSG("<reply xmlns='urn:xmpp:reply:0' id='m1'/>"));
	g_assert_true(x2_reply_parse(m, &r));
	g_assert_null(r.to);
	x2_reply_clear(&r);
	xmlnode_free(m);
}

static void
test_reply_parse_rejects(void)
{
	X2Reply r;
	xmlnode *m = parse(RMSG("<reply xmlns='urn:xmpp:reply:0'/>"));

	g_assert_false(x2_reply_parse(m, &r));
	xmlnode_free(m);
	m = parse(RMSG("<reply xmlns='urn:xmpp:reply:0' id=''/>"));
	g_assert_false(x2_reply_parse(m, &r));
	xmlnode_free(m);
	m = parse(RMSG("<reply xmlns='urn:other' id='m1'/>"));
	g_assert_false(x2_reply_parse(m, &r));
	xmlnode_free(m);
	m = parse(RMSG("<body>x</body>"));
	g_assert_false(x2_reply_parse(m, &r));
	xmlnode_free(m);
}

static void
check_unquote(const char *in, const char *want)
{
	char *s = x2_reply_unquote(in);

	g_assert_cmpstr(s, ==, want);
	g_free(s);
}

static void
test_reply_unquote(void)
{
	check_unquote("> Anna wrote:\n> Hi, how are you?\n", "Hi, how are you?\n");
	check_unquote("> Hi\n> there", "Hi\nthere");
	check_unquote(">> nested\n", "nested\n");
	check_unquote("plain", "plain");
	/* a single line that ends in a colon is a quote, not an introduction */
	check_unquote("> what time:", "what time:");
	check_unquote("", "");
	g_assert_null(x2_reply_unquote("a\xFF" "b"));
}

static void
test_fallback_set_body(void)
{
	xmlnode *m = parse("<message xmlns='jabber:client'><body>old</body>"
		"<html xmlns='http://jabber.org/protocol/xhtml-im'>"
		"<body xmlns='http://www.w3.org/1999/xhtml'>old</body></html>"
		"</message>");
	char *t;

	x2_fallback_set_body(m, "new text");
	t = xmlnode_get_data(xmlnode_get_child(m, "body"));
	g_assert_cmpstr(t, ==, "new text");
	g_free(t);
	g_assert_cmpstr(xmlnode_get_namespace(xmlnode_get_child(m, "body")), ==,
	                "jabber:client");
	g_assert_null(xmlnode_get_child_with_namespace(m, "html",
	              "http://jabber.org/protocol/xhtml-im"));
	xmlnode_free(m);

	/* without a body one is created */
	m = parse("<message xmlns='jabber:client'/>");
	x2_fallback_set_body(m, "x");
	t = xmlnode_get_data(xmlnode_get_child(m, "body"));
	g_assert_cmpstr(t, ==, "x");
	g_free(t);
	xmlnode_free(m);
}

/* ---- reaction log ---- */

static void
test_reactlog_verdicts(void)
{
	X2ReactLog *l = x2_reactlog_new(8);

	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 100, "a"), ==,
	                X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 101, "a"), ==,
	                X2_REACT_SAME);
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 102, "a\nb"), ==,
	                X2_REACT_NEW);
	/* older than the newest accepted set */
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 50, "c"), ==,
	                X2_REACT_STALE);
	/* the stale set did not replace anything */
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 103, "a\nb"), ==,
	                X2_REACT_SAME);
	/* the same second is not stale */
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 103, ""), ==,
	                X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 104, ""), ==,
	                X2_REACT_SAME);
	x2_reactlog_free(l);
}

static void
test_reactlog_keys_are_independent(void)
{
	X2ReactLog *l = x2_reactlog_new(8);

	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "s", 1, "a"), ==, X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "q", "t", "s", 1, "a"), ==, X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "p", "u", "s", 1, "a"), ==, X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "r", 1, "a"), ==, X2_REACT_NEW);
	/* an empty set of an unknown sender is news too */
	g_assert_cmpint(x2_reactlog_update(l, "p", "t", "z", 1, ""), ==, X2_REACT_NEW);
	x2_reactlog_free(l);
}

static void
test_reactlog_bounded(void)
{
	X2ReactLog *l = x2_reactlog_new(2);

	x2_reactlog_update(l, "p", "t1", "s", 1, "a");
	x2_reactlog_update(l, "p", "t2", "s", 1, "a");
	x2_reactlog_update(l, "p", "t3", "s", 1, "a");
	/* the oldest was forgotten, the newest two stay */
	g_assert_cmpint(x2_reactlog_update(l, "p", "t1", "s", 1, "a"), ==, X2_REACT_NEW);
	g_assert_cmpint(x2_reactlog_update(l, "p", "t3", "s", 1, "a"), ==, X2_REACT_SAME);
	x2_reactlog_free(l);
}

/* ---- corrlog info ---- */

static void
test_corrlog_info(void)
{
	X2CorrLog *l = x2_corrlog_new(2);
	X2CorrInfo i;

	g_assert_false(x2_corrlog_info(l, "p", "m1", &i));
	x2_corrlog_set_info(l, "p", "m1", "Bob", "hello");
	g_assert_true(x2_corrlog_info(l, "p", "m1", &i));
	g_assert_cmpstr(i.who, ==, "Bob");
	g_assert_cmpstr(i.text, ==, "hello");
	/* the first entry of an id stands */
	x2_corrlog_set_info(l, "p", "m1", "Mallory", "evil");
	g_assert_true(x2_corrlog_info(l, "p", "m1", &i));
	g_assert_cmpstr(i.who, ==, "Bob");
	/* per conversation */
	g_assert_false(x2_corrlog_info(l, "q", "m1", &i));
	/* NULL parts are fine */
	x2_corrlog_set_info(l, "p", "m2", NULL, NULL);
	g_assert_true(x2_corrlog_info(l, "p", "m2", &i));
	g_assert_null(i.who);
	g_assert_null(i.text);
	/* bounded: the oldest goes */
	x2_corrlog_set_info(l, "p", "m3", "C", "c");
	g_assert_false(x2_corrlog_info(l, "p", "m1", &i));
	g_assert_true(x2_corrlog_info(l, "p", "m3", &i));
	x2_corrlog_free(l);
}

static void
test_corrlog_info_independent_of_authors(void)
{
	X2CorrLog *l = x2_corrlog_new(4);
	X2CorrInfo i;

	x2_corrlog_record(l, "p", "m1", "bob@x");
	g_assert_false(x2_corrlog_info(l, "p", "m1", &i));
	x2_corrlog_set_info(l, "p", "m9", "Bob", "t");
	g_assert_cmpint(x2_corrlog_check(l, "p", "m9", "bob@x"), ==,
	                X2_CORR_UNKNOWN);
	x2_corrlog_free(l);
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/msgref/snippet", test_snippet);
	g_test_add_func("/msgref/snippet-utf8", test_snippet_utf8);
	g_test_add_func("/msgref/clean-name", test_clean_name);
	g_test_add_func("/msgref/snippet-controls", test_snippet_drops_controls_and_bidi);
	g_test_add_func("/reactions/valid", test_reaction_valid);
	g_test_add_func("/reactions/too-long", test_reaction_too_long);
	g_test_add_func("/reactions/parse", test_reactions_parse);
	g_test_add_func("/reactions/parse-empty", test_reactions_parse_empty_set);
	g_test_add_func("/reactions/parse-rejects", test_reactions_parse_rejects);
	g_test_add_func("/reactions/parse-capped", test_reactions_parse_capped);
	g_test_add_func("/reactions/build", test_reactions_build);
	g_test_add_func("/reactions/build-edge", test_reactions_build_empty_and_invalid);
	g_test_add_func("/retract/parse", test_retract_parse);
	g_test_add_func("/retract/reason", test_retract_parse_reason);
	g_test_add_func("/retract/moderated", test_retract_parse_moderated);
	g_test_add_func("/retract/moderated-no-by",
	                test_retract_parse_moderated_without_by);
	g_test_add_func("/retract/experimental", test_retract_parse_experimental_forms);
	g_test_add_func("/retract/rejects", test_retract_parse_rejects);
	g_test_add_func("/retract/build", test_retract_build);
	g_test_add_func("/reply/parse", test_reply_parse);
	g_test_add_func("/reply/rejects", test_reply_parse_rejects);
	g_test_add_func("/reply/unquote", test_reply_unquote);
	g_test_add_func("/fallback/set-body", test_fallback_set_body);
	g_test_add_func("/msgref/is-reference", test_is_reference);
	g_test_add_func("/reactlog/verdicts", test_reactlog_verdicts);
	g_test_add_func("/reactlog/keys", test_reactlog_keys_are_independent);
	g_test_add_func("/reactlog/bounded", test_reactlog_bounded);
	g_test_add_func("/corrlog/info", test_corrlog_info);
	g_test_add_func("/corrlog/info-independent",
	                test_corrlog_info_independent_of_authors);
	return g_test_run();
}
