/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/pep_publish.c: the publish-options data form. */
#include <string.h>

#include <glib.h>

#include "x2test.h"

#include "pep_publish.h"

static void
test_custom_pairs(void)
{
	const char *const pairs[] = { "a", "1", "b", "2", NULL };
	xmlnode *po = x2_pep_publish_options_new(pairs);
	xmlnode *x = xmlnode_get_child(po, "x");
	char *s = xmlnode_to_str(po, NULL);

	g_assert_cmpstr(xmlnode_get_namespace(x), ==, "jabber:x:data");
	g_assert_cmpstr(xmlnode_get_attrib(x, "type"), ==, "submit");
	g_assert_nonnull(strstr(s, "<field var='FORM_TYPE' type='hidden'>"
	                           "<value>" X2_NS_PUBSUB_PUBLISH_OPTIONS
	                           "</value></field><field var='a'>"
	                           "<value>1</value></field><field var='b'>"
	                           "<value>2</value></field>"));
	g_free(s);
	xmlnode_free(po);
}

static void
test_odd_pair_ends_list(void)
{
	const char *const pairs[] = { "a", "1", "dangling", NULL };
	xmlnode *po = x2_pep_publish_options_new(pairs);
	char *s = xmlnode_to_str(po, NULL);

	g_assert_null(strstr(s, "dangling"));
	g_free(s);
	xmlnode_free(po);
}

static void
test_no_pairs(void)
{
	xmlnode *po = x2_pep_publish_options_new(NULL);
	xmlnode *x = xmlnode_get_child(po, "x");

	g_assert_nonnull(xmlnode_get_child(x, "field"));
	g_assert_null(xmlnode_get_child(x, "field")->next);
	xmlnode_free(po);
}

static void
test_persistent_pairs(void)
{
	xmlnode *po = x2_pep_publish_options_new(x2_pep_pairs_persistent);
	char *s = xmlnode_to_str(po, NULL);

	g_assert_nonnull(strstr(s, "pubsub#access_model"));
	g_assert_nonnull(strstr(s, "<value>whitelist</value>"));
	g_assert_nonnull(strstr(s, "<value>max</value>"));
	g_free(s);
	xmlnode_free(po);
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/pep_publish/custom-pairs", test_custom_pairs);
	g_test_add_func("/pep_publish/odd-pair", test_odd_pair_ends_list);
	g_test_add_func("/pep_publish/no-pairs", test_no_pairs);
	g_test_add_func("/pep_publish/persistent", test_persistent_pairs);
	return g_test_run();
}
