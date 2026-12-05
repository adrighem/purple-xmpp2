/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/srvmerge.c: XEP-0368 SRV target order. */
#include <glib.h>

#include "srvmerge.h"

#define T(h, p, prio) { (char *)(h), (p), (prio), 0, FALSE }

static const X2SrvTarget *
at(GPtrArray *a, guint i)
{
	return g_ptr_array_index(a, i);
}

static void
check(GPtrArray *a, guint i, const char *host, guint port, gboolean tls)
{
	g_assert_cmpuint(i, <, a->len);
	g_assert_cmpstr(at(a, i)->host, ==, host);
	g_assert_cmpuint(at(a, i)->port, ==, port);
	g_assert_cmpint(at(a, i)->direct_tls, ==, tls);
}

static void
test_tie_prefers_direct_tls(void)
{
	X2SrvTarget tls[] = { T("a", 5223, 10) };
	X2SrvTarget plain[] = { T("a", 5222, 10) };
	GPtrArray *m = x2_srv_merge(tls, 1, plain, 1);

	g_assert_cmpuint(m->len, ==, 2);
	check(m, 0, "a", 5223, TRUE);
	check(m, 1, "a", 5222, FALSE);
	g_ptr_array_unref(m);
}

static void
test_priority_wins(void)
{
	/* A better STARTTLS record goes before a worse direct TLS one. */
	X2SrvTarget tls[] = { T("t1", 443, 5), T("t2", 5223, 20) };
	X2SrvTarget plain[] = { T("p1", 5222, 0), T("p2", 5222, 5),
	                        T("p3", 5222, 30) };
	GPtrArray *m = x2_srv_merge(tls, 2, plain, 3);

	g_assert_cmpuint(m->len, ==, 5);
	check(m, 0, "p1", 5222, FALSE);
	check(m, 1, "t1", 443, TRUE);
	check(m, 2, "p2", 5222, FALSE);
	check(m, 3, "t2", 5223, TRUE);
	check(m, 4, "p3", 5222, FALSE);
	g_ptr_array_unref(m);
}

static void
test_keeps_resolver_order(void)
{
	/* Equal priorities in one list stay as the resolver shuffled them. */
	X2SrvTarget tls[] = { T("t-b", 1, 0), T("t-a", 2, 0) };
	X2SrvTarget plain[] = { T("p-b", 3, 0), T("p-a", 4, 0) };
	GPtrArray *m = x2_srv_merge(tls, 2, plain, 2);

	g_assert_cmpuint(m->len, ==, 4);
	check(m, 0, "t-b", 1, TRUE);
	check(m, 1, "t-a", 2, TRUE);
	check(m, 2, "p-b", 3, FALSE);
	check(m, 3, "p-a", 4, FALSE);
	g_ptr_array_unref(m);
}

static void
test_drops_unusable(void)
{
	X2SrvTarget tls[] = { T(".", 0, 0) };
	X2SrvTarget plain[] = { T("", 5222, 0), T("ok", 0, 0), T("ok", 5222, 1),
	                        { NULL, 5222, 2, 0, FALSE } };
	GPtrArray *m = x2_srv_merge(tls, 1, plain, 4);

	g_assert_cmpuint(m->len, ==, 1);
	check(m, 0, "ok", 5222, FALSE);
	g_ptr_array_unref(m);

	m = x2_srv_merge(NULL, 0, NULL, 0);
	g_assert_cmpuint(m->len, ==, 0);
	g_ptr_array_unref(m);
}

static void
test_one_side_only(void)
{
	X2SrvTarget tls[] = { T("t", 5223, 3), T("u", 5223, 1) };
	GPtrArray *m = x2_srv_merge(tls, 2, NULL, 0);

	/* No re-sorting within a list: the resolver order is trusted. */
	g_assert_cmpuint(m->len, ==, 2);
	check(m, 0, "t", 5223, TRUE);
	check(m, 1, "u", 5223, TRUE);
	g_ptr_array_unref(m);
}

static void
free_targets(GArray *a)
{
	guint i;

	for (i = 0; i < a->len; i++)
		g_free(g_array_index(a, X2SrvTarget, i).host);
	g_array_free(a, TRUE);
}

static void
test_override(void)
{
	GArray *tls = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	GArray *plain = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	X2SrvTarget *t;

	g_assert_true(x2_srv_parse_override(
		"tls:localhost:19223:0:5,tcp:example.org:5222:10:0,tls:h:1:2:3",
		tls, plain));
	g_assert_cmpuint(tls->len, ==, 2);
	g_assert_cmpuint(plain->len, ==, 1);
	t = &g_array_index(tls, X2SrvTarget, 0);
	g_assert_cmpstr(t->host, ==, "localhost");
	g_assert_cmpuint(t->port, ==, 19223);
	g_assert_cmpuint(t->weight, ==, 5);
	g_assert_true(t->direct_tls);
	t = &g_array_index(plain, X2SrvTarget, 0);
	g_assert_cmpstr(t->host, ==, "example.org");
	g_assert_cmpuint(t->priority, ==, 10);
	g_assert_false(t->direct_tls);

	/* malformed: nothing appended */
	g_assert_false(x2_srv_parse_override("tls:a:1:0", tls, plain));
	g_assert_false(x2_srv_parse_override("udp:a:1:0:0", tls, plain));
	g_assert_false(x2_srv_parse_override("tls:a:0:0:0", tls, plain));
	g_assert_false(x2_srv_parse_override("tls:a:70000:0:0", tls, plain));
	g_assert_false(x2_srv_parse_override("tls::1:0:0", tls, plain));
	g_assert_false(x2_srv_parse_override("tls:a:1:0:0,tcp:b:x:0:0",
	                                     tls, plain));
	g_assert_false(x2_srv_parse_override("", tls, plain));
	g_assert_false(x2_srv_parse_override(NULL, tls, plain));
	g_assert_cmpuint(tls->len, ==, 2);
	g_assert_cmpuint(plain->len, ==, 1);
	free_targets(tls);
	free_targets(plain);
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/srvmerge/tie-prefers-direct-tls",
	                test_tie_prefers_direct_tls);
	g_test_add_func("/srvmerge/priority-wins", test_priority_wins);
	g_test_add_func("/srvmerge/keeps-resolver-order",
	                test_keeps_resolver_order);
	g_test_add_func("/srvmerge/drops-unusable", test_drops_unusable);
	g_test_add_func("/srvmerge/one-side-only", test_one_side_only);
	g_test_add_func("/srvmerge/override", test_override);
	return g_test_run();
}
