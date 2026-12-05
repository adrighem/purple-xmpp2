/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/csi.c: XEP-0352 state decisions. */
#include <glib.h>

#include "csi.h"

static void
test_wanted(void)
{
	g_assert_cmpint(x2_csi_wanted(FALSE, FALSE), ==, X2_CSI_ACTIVE);
	g_assert_cmpint(x2_csi_wanted(TRUE, FALSE), ==, X2_CSI_INACTIVE);
	g_assert_cmpint(x2_csi_wanted(FALSE, TRUE), ==, X2_CSI_INACTIVE);
	g_assert_cmpint(x2_csi_wanted(TRUE, TRUE), ==, X2_CSI_INACTIVE);
}

static void
test_fresh_session(void)
{
	/* the server starts active: nothing to say while active */
	g_assert_cmpint(x2_csi_decide(X2_CSI_NONE, FALSE, X2_CSI_ACTIVE), ==,
	                X2_CSI_NONE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_NONE, TRUE, X2_CSI_ACTIVE), ==,
	                X2_CSI_NONE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_NONE, FALSE, X2_CSI_INACTIVE), ==,
	                X2_CSI_INACTIVE);
}

static void
test_changes_only(void)
{
	g_assert_cmpint(x2_csi_decide(X2_CSI_INACTIVE, FALSE, X2_CSI_INACTIVE),
	                ==, X2_CSI_NONE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_INACTIVE, FALSE, X2_CSI_ACTIVE),
	                ==, X2_CSI_ACTIVE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_ACTIVE, FALSE, X2_CSI_ACTIVE), ==,
	                X2_CSI_NONE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_ACTIVE, FALSE, X2_CSI_INACTIVE),
	                ==, X2_CSI_INACTIVE);
}

static void
test_resumed_reasserts(void)
{
	g_assert_cmpint(x2_csi_decide(X2_CSI_INACTIVE, TRUE, X2_CSI_INACTIVE),
	                ==, X2_CSI_INACTIVE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_ACTIVE, TRUE, X2_CSI_ACTIVE), ==,
	                X2_CSI_ACTIVE);
	g_assert_cmpint(x2_csi_decide(X2_CSI_INACTIVE, TRUE, X2_CSI_ACTIVE), ==,
	                X2_CSI_ACTIVE);
}

static void
test_elements(void)
{
	g_assert_cmpstr(x2_csi_element(X2_CSI_ACTIVE), ==,
	                "<active xmlns='urn:xmpp:csi:0'/>");
	g_assert_cmpstr(x2_csi_element(X2_CSI_INACTIVE), ==,
	                "<inactive xmlns='urn:xmpp:csi:0'/>");
	g_assert_null(x2_csi_element(X2_CSI_NONE));
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/csi/wanted", test_wanted);
	g_test_add_func("/csi/fresh-session", test_fresh_session);
	g_test_add_func("/csi/changes-only", test_changes_only);
	g_test_add_func("/csi/resumed-reasserts", test_resumed_reasserts);
	g_test_add_func("/csi/elements", test_elements);
	return g_test_run();
}
