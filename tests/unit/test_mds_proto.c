/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/mds_proto.c: the XEP-0490 publication. */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "mds_proto.h"

static void
check_field(xmlnode *form, const char *var, const char *want)
{
	xmlnode *f;

	for (f = xmlnode_get_child(form, "field"); f;
	     f = xmlnode_get_next_twin(f)) {
		if (g_strcmp0(xmlnode_get_attrib(f, "var"), var) == 0) {
			char *v = xmlnode_get_data(xmlnode_get_child(f, "value"));

			g_assert_cmpstr(v, ==, want);
			g_free(v);
			return;
		}
	}
	g_assert_not_reached();
}

static void
test_publish_shape(void)
{
	xmlnode *p = x2_mds_publish_new("romeo@montague.lit",
	                                "juliet@capulet.lit", "abc-123");
	xmlnode *publish, *item, *disp, *sid, *form;

	g_assert_nonnull(p);
	g_assert_cmpstr(xmlnode_get_namespace(p), ==, X2_NS_PUBSUB);
	publish = xmlnode_get_child(p, "publish");
	g_assert_cmpstr(xmlnode_get_attrib(publish, "node"), ==,
	                "urn:xmpp:mds:displayed:0");
	item = xmlnode_get_child(publish, "item");
	g_assert_cmpstr(xmlnode_get_attrib(item, "id"), ==, "romeo@montague.lit");
	disp = xmlnode_get_child(item, "displayed");
	g_assert_cmpstr(xmlnode_get_namespace(disp), ==,
	                "urn:xmpp:mds:displayed:0");
	sid = xmlnode_get_child(disp, "stanza-id");
	g_assert_cmpstr(xmlnode_get_namespace(sid), ==, "urn:xmpp:sid:0");
	g_assert_cmpstr(xmlnode_get_attrib(sid, "by"), ==, "juliet@capulet.lit");
	g_assert_cmpstr(xmlnode_get_attrib(sid, "id"), ==, "abc-123");

	form = xmlnode_get_child(xmlnode_get_child(p, "publish-options"), "x");
	g_assert_cmpstr(xmlnode_get_namespace(form), ==, "jabber:x:data");
	g_assert_cmpstr(xmlnode_get_attrib(form, "type"), ==, "submit");
	check_field(form, "FORM_TYPE", X2_NS_PUBSUB_PUBLISH_OPTIONS);
	check_field(form, "pubsub#persist_items", "true");
	check_field(form, "pubsub#max_items", "max");
	check_field(form, "pubsub#send_last_published_item", "never");
	check_field(form, "pubsub#access_model", "whitelist");
	xmlnode_free(p);
}

static void
test_publish_escapes(void)
{
	xmlnode *p = x2_mds_publish_new("r@x", "j@y", "a'b<c>&");
	char *s = xmlnode_to_str(p, NULL);

	g_assert_null(strstr(s, "a'b<c>&"));
	g_free(s);
	xmlnode_free(p);
}

static void
test_publish_rejects_incomplete(void)
{
	g_assert_null(x2_mds_publish_new(NULL, "j@y", "id"));
	g_assert_null(x2_mds_publish_new("r@x", NULL, "id"));
	g_assert_null(x2_mds_publish_new("r@x", "j@y", NULL));
	g_assert_null(x2_mds_publish_new("", "j@y", "id"));
	g_assert_null(x2_mds_publish_new("r@x", "j@y", ""));
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/mds/shape", test_publish_shape);
	g_test_add_func("/mds/escapes", test_publish_escapes);
	g_test_add_func("/mds/incomplete", test_publish_rejects_incomplete);
	return g_test_run();
}
