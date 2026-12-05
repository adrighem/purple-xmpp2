/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/bookmarks.c: XEP-0402 and XEP-0048 parse and build. */
#include <glib.h>
#include <string.h>

#include "x2test.h"

#include "bookmarks.h"

#define BM "xmlns='urn:xmpp:bookmarks:1'"
#define PS "xmlns='http://jabber.org/protocol/pubsub#event'"

static xmlnode *
parse(const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);

	g_assert_nonnull(n);
	return n;
}

static void
test_normalize(void)
{
	char *j;

	j = x2_bookmark_normalize_jid("Room@Conf.Example.ORG");
	g_assert_cmpstr(j, ==, "room@conf.example.org");
	g_free(j);
	g_assert_null(x2_bookmark_normalize_jid(NULL));
	g_assert_null(x2_bookmark_normalize_jid(""));
	g_assert_null(x2_bookmark_normalize_jid("conf.example.org"));
	g_assert_null(x2_bookmark_normalize_jid("@conf.example.org"));
	g_assert_null(x2_bookmark_normalize_jid("room@"));
	g_assert_null(x2_bookmark_normalize_jid("room@conf/nick"));
	g_assert_null(x2_bookmark_normalize_jid("a@b@c"));
	g_assert_null(x2_bookmark_normalize_jid("ro om@conf"));
	g_assert_null(x2_bookmark_normalize_jid("room@conf\n"));
	g_assert_null(x2_bookmark_normalize_jid("room@\xff"));
}

/* A room password typed locally is never published; the server's stays */
static void
test_limit_password(void)
{
	X2Bookmark *local = x2_bookmark_new("room@conf.example.org");
	X2Bookmark *known = x2_bookmark_new("room@conf.example.org");

	local->password = g_strdup("typed-here");
	/* a room the server does not know: no password goes out */
	x2_bookmark_limit_password(local, NULL);
	g_assert_null(local->password);

	/* the server has none: still none, so a later comparison sees no change */
	local->password = g_strdup("typed-here");
	x2_bookmark_limit_password(local, known);
	g_assert_null(local->password);
	g_assert_true(x2_bookmark_equal(local, known));

	/* the server has one: it is kept, whatever is typed here */
	known->password = g_strdup("from-server");
	local->password = g_strdup("typed-here");
	x2_bookmark_limit_password(local, known);
	g_assert_cmpstr(local->password, ==, "from-server");
	g_assert_true(x2_bookmark_equal(local, known));
	x2_bookmark_free(local);
	x2_bookmark_free(known);
}

static void
test_parse_items(void)
{
	xmlnode *items = parse("<items node='urn:xmpp:bookmarks:1'>"
		"<item id='Oberon@conf.example.org'>"
		"<conference " BM " name='Council' autojoin='true'>"
		"<nick>Puck</nick><password>s3cret</password>"
		"<extensions><x xmlns='urn:other'/></extensions></conference>"
		"</item>"
		"<item id='quiet@conf.example.org'><conference " BM "/></item>"
		"</items>");
	GList *l = x2_bookmarks_parse_items(items, NULL);
	X2Bookmark *b;

	g_assert_cmpuint(g_list_length(l), ==, 2);
	b = l->data;
	g_assert_cmpstr(b->jid, ==, "oberon@conf.example.org");
	g_assert_cmpstr(b->name, ==, "Council");
	g_assert_cmpstr(b->nick, ==, "Puck");
	g_assert_cmpstr(b->password, ==, "s3cret");
	g_assert_true(b->autojoin);
	g_assert_nonnull(xmlnode_get_child(b->raw, "extensions"));
	b = l->next->data;
	g_assert_cmpstr(b->jid, ==, "quiet@conf.example.org");
	g_assert_null(b->name);
	g_assert_null(b->nick);
	g_assert_false(b->autojoin);
	x2_bookmarks_free(l);
	xmlnode_free(items);
}

static void
test_parse_items_hostile(void)
{
	xmlnode *items = parse("<items node='urn:xmpp:bookmarks:1'>"
		/* a resource in the id */
		"<item id='r@conf/nick'><conference " BM "/></item>"
		/* no id, wrong namespace, not a conference, two payloads */
		"<item><conference " BM "/></item>"
		"<item id='a@conf'><conference xmlns='urn:other'/></item>"
		"<item id='b@conf'><other " BM "/></item>"
		"<item id='c@conf'><x xmlns='urn:other'/><conference " BM "/></item>"
		/* control characters and blanks in text */
		"<item id='ok@conf'><conference " BM " name='  a&#10;b&#9;c  '>"
		"<nick>   </nick></conference></item>"
		"</items>");
	GList *l = x2_bookmarks_parse_items(items, NULL);
	X2Bookmark *b;

	g_assert_cmpuint(g_list_length(l), ==, 1);
	b = l->data;
	g_assert_cmpstr(b->jid, ==, "ok@conf");
	g_assert_cmpstr(b->name, ==, "a b c");
	g_assert_null(b->nick);
	x2_bookmarks_free(l);
	xmlnode_free(items);
}

static void
test_parse_retract(void)
{
	xmlnode *items = parse("<items node='urn:xmpp:bookmarks:1'>"
		"<retract id='Gone@conf.example.org'/>"
		"<retract id='bad'/>"
		"<item id='new@conf.example.org'><conference " BM "/></item>"
		"</items>");
	GList *retracted = NULL, *l = x2_bookmarks_parse_items(items, &retracted);

	g_assert_cmpuint(g_list_length(l), ==, 1);
	g_assert_cmpuint(g_list_length(retracted), ==, 1);
	g_assert_cmpstr(retracted->data, ==, "gone@conf.example.org");
	x2_bookmarks_free(l);
	g_list_free_full(retracted, g_free);
	xmlnode_free(items);
}

static void
test_parse_limit(void)
{
	GString *xml = g_string_new("<items node='urn:xmpp:bookmarks:1'>");
	xmlnode *items;
	GList *l;
	int i;

	for (i = 0; i < X2_BOOKMARKS_MAX + 50; i++)
		g_string_append_printf(xml, "<item id='r%d@conf'><conference "
		                       BM "/></item>", i);
	g_string_append(xml, "</items>");
	items = parse(xml->str);
	l = x2_bookmarks_parse_items(items, NULL);
	g_assert_cmpuint(g_list_length(l), ==, X2_BOOKMARKS_MAX);
	x2_bookmarks_free(l);
	xmlnode_free(items);
	g_string_free(xml, TRUE);
}

static void
test_text_bounds(void)
{
	GString *xml = g_string_new("<items node='urn:xmpp:bookmarks:1'>"
		"<item id='long@conf'><conference " BM " name='");
	xmlnode *items;
	GList *l;
	int i;

	for (i = 0; i < 1000; i++)
		g_string_append_c(xml, 'n');
	g_string_append(xml, "'><password>");
	for (i = 0; i < 1000; i++)
		g_string_append_c(xml, 'p');
	g_string_append(xml, "</password></conference></item></items>");
	items = parse(xml->str);
	l = x2_bookmarks_parse_items(items, NULL);
	g_assert_cmpuint(g_list_length(l), ==, 1);
	g_assert_cmpuint(strlen(((X2Bookmark *)l->data)->name), ==,
	                 X2_BOOKMARK_TEXT_MAX);
	/* an over-long password is dropped, not cut: a cut one cannot work */
	g_assert_null(((X2Bookmark *)l->data)->password);
	x2_bookmarks_free(l);
	xmlnode_free(items);
	g_string_free(xml, TRUE);
}

static void
test_build_item(void)
{
	X2Bookmark *b = x2_bookmark_new("room@conf.example.org");
	xmlnode *item, *conf;
	char *s;

	b->name = g_strdup("Room");
	b->nick = g_strdup("me");
	b->password = g_strdup("<&>");
	b->autojoin = TRUE;
	item = x2_bookmark_build_item(b);
	g_assert_cmpstr(xmlnode_get_attrib(item, "id"), ==,
	                "room@conf.example.org");
	conf = xmlnode_get_child_with_namespace(item, "conference",
	                                        X2_NS_BOOKMARKS);
	g_assert_nonnull(conf);
	g_assert_cmpstr(xmlnode_get_attrib(conf, "name"), ==, "Room");
	g_assert_cmpstr(xmlnode_get_attrib(conf, "autojoin"), ==, "true");
	s = xmlnode_get_data(xmlnode_get_child(conf, "password"));
	g_assert_cmpstr(s, ==, "<&>");
	g_free(s);
	/* the escaped text round-trips through the wire form */
	s = xmlnode_to_str(item, NULL);
	g_assert_null(strstr(s, "<&>"));
	g_free(s);
	xmlnode_free(item);
	x2_bookmark_free(b);
}

static void
test_build_keeps_extensions(void)
{
	xmlnode *items = parse("<items node='urn:xmpp:bookmarks:1'>"
		"<item id='r@conf'><conference " BM " name='Old' autojoin='true'>"
		"<nick>old</nick><extensions><x xmlns='urn:other'/></extensions>"
		"</conference></item></items>");
	GList *l = x2_bookmarks_parse_items(items, NULL);
	X2Bookmark *b = l->data;
	xmlnode *item, *conf;
	char *s;

	g_free(b->name);
	b->name = g_strdup("New");
	g_free(b->nick);
	b->nick = NULL;
	b->autojoin = FALSE;
	item = x2_bookmark_build_item(b);
	conf = xmlnode_get_child(item, "conference");
	g_assert_cmpstr(xmlnode_get_attrib(conf, "name"), ==, "New");
	g_assert_cmpstr(xmlnode_get_attrib(conf, "autojoin"), ==, "false");
	g_assert_null(xmlnode_get_child(conf, "nick"));
	g_assert_nonnull(xmlnode_get_child(conf, "extensions"));
	/* the original is untouched */
	s = xmlnode_get_data(xmlnode_get_child(b->raw, "nick"));
	g_assert_cmpstr(s, ==, "old");
	g_free(s);
	xmlnode_free(item);
	x2_bookmarks_free(l);
	xmlnode_free(items);
}

static void
test_equal(void)
{
	X2Bookmark *a = x2_bookmark_new("r@conf"), *b = x2_bookmark_new("r@conf");

	g_assert_true(x2_bookmark_equal(a, b));
	/* empty and absent are the same */
	a->name = g_strdup("");
	g_assert_true(x2_bookmark_equal(a, b));
	a->nick = g_strdup("n");
	g_assert_false(x2_bookmark_equal(a, b));
	b->nick = g_strdup("n");
	g_assert_true(x2_bookmark_equal(a, b));
	b->autojoin = TRUE;
	g_assert_false(x2_bookmark_equal(a, b));
	x2_bookmark_free(a);
	x2_bookmark_free(b);
}

static void
test_publish_options(void)
{
	xmlnode *po = x2_bookmark_publish_options();
	xmlnode *x = xmlnode_get_child_with_namespace(po, "x", "jabber:x:data");
	xmlnode *f;
	GString *seen = g_string_new(NULL);

	g_assert_nonnull(x);
	g_assert_cmpstr(xmlnode_get_attrib(x, "type"), ==, "submit");
	for (f = xmlnode_get_child(x, "field"); f; f = xmlnode_get_next_twin(f)) {
		char *v = xmlnode_get_data(xmlnode_get_child(f, "value"));

		g_string_append_printf(seen, "%s=%s;",
		                       xmlnode_get_attrib(f, "var"), v);
		g_free(v);
	}
	g_assert_cmpstr(seen->str, ==,
		"FORM_TYPE=http://jabber.org/protocol/pubsub#publish-options;"
		"pubsub#persist_items=true;pubsub#max_items=max;"
		"pubsub#send_last_published_item=never;"
		"pubsub#access_model=whitelist;");
	g_string_free(seen, TRUE);
	xmlnode_free(po);
}

#define LEGACY "xmlns='storage:bookmarks'"

static void
test_legacy_parse(void)
{
	xmlnode *st = parse("<storage " LEGACY ">"
		"<url name='x' url='http://example.org'/>"
		"<conference name='Room' autojoin='1' jid='Room@Conf.Example.org'>"
		"<nick>me</nick></conference>"
		"<conference jid='bad'/>"
		"</storage>");
	GList *l = x2_bookmarks_parse_storage(st);
	X2Bookmark *b;

	g_assert_cmpuint(g_list_length(l), ==, 1);
	b = l->data;
	g_assert_cmpstr(b->jid, ==, "room@conf.example.org");
	g_assert_cmpstr(b->name, ==, "Room");
	g_assert_true(b->autojoin);
	g_assert_cmpstr(b->nick, ==, "me");
	x2_bookmarks_free(l);
	xmlnode_free(st);
}

static void
test_legacy_write_preserves(void)
{
	xmlnode *st = parse("<storage " LEGACY ">"
		"<url name='x' url='http://example.org'/>"
		"<conference name='A' autojoin='false' jid='a@conf'>"
		"<nick>n</nick><custom/></conference>"
		"<conference name='B' jid='b@conf'/>"
		"</storage>");
	X2Bookmark *b = x2_bookmark_new("a@conf");
	xmlnode *c;
	guint conferences = 0, urls = 0;

	b->name = g_strdup("A2");
	b->autojoin = TRUE;
	x2_bookmark_storage_set(st, b);
	for (c = st->child; c; c = c->next) {
		if (c->type != XMLNODE_TYPE_TAG)
			continue;
		if (!strcmp(c->name, "conference")) {
			conferences++;
			if (!g_strcmp0(xmlnode_get_attrib(c, "jid"), "a@conf")) {
				g_assert_cmpstr(xmlnode_get_attrib(c, "name"), ==, "A2");
				g_assert_cmpstr(xmlnode_get_attrib(c, "autojoin"), ==,
				                "true");
				/* our nick is gone, the foreign child stays */
				g_assert_null(xmlnode_get_child(c, "nick"));
				g_assert_nonnull(xmlnode_get_child(c, "custom"));
			}
		} else if (!strcmp(c->name, "url"))
			urls++;
	}
	g_assert_cmpuint(conferences, ==, 2);
	g_assert_cmpuint(urls, ==, 1);

	/* a new room is appended */
	x2_bookmark_free(b);
	b = x2_bookmark_new("c@conf");
	x2_bookmark_storage_set(st, b);
	x2_bookmark_storage_remove(st, "b@conf");
	x2_bookmark_storage_remove(st, "nothere@conf");
	{
		GList *l = x2_bookmarks_parse_storage(st);

		g_assert_cmpuint(g_list_length(l), ==, 2);
		x2_bookmarks_free(l);
	}
	x2_bookmark_free(b);
	xmlnode_free(st);
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/bookmarks/normalize", test_normalize);
	g_test_add_func("/bookmarks/parse-items", test_parse_items);
	g_test_add_func("/bookmarks/parse-items-hostile",
	                test_parse_items_hostile);
	g_test_add_func("/bookmarks/parse-retract", test_parse_retract);
	g_test_add_func("/bookmarks/parse-limit", test_parse_limit);
	g_test_add_func("/bookmarks/text-bounds", test_text_bounds);
	g_test_add_func("/bookmarks/build-item", test_build_item);
	g_test_add_func("/bookmarks/build-keeps-extensions",
	                test_build_keeps_extensions);
	g_test_add_func("/bookmarks/equal", test_equal);
	g_test_add_func("/bookmarks/limit-password", test_limit_password);
	g_test_add_func("/bookmarks/publish-options", test_publish_options);
	g_test_add_func("/bookmarks/legacy-parse", test_legacy_parse);
	g_test_add_func("/bookmarks/legacy-write-preserves",
	                test_legacy_write_preserves);
	return g_test_run();
}
