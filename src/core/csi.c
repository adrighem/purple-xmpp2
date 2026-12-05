/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file csi.c XEP-0352 client state indication decisions, see csi.h
 */
#include "csi.h"

gboolean
x2_csi_features_offer(const xmlnode *features)
{
	g_return_val_if_fail(features != NULL, FALSE);

	if (xmlnode_get_child(features, "starttls") != NULL ||
	    xmlnode_get_child(features, "mechanisms") != NULL)
		return FALSE;
	return xmlnode_get_child_with_namespace(features, "csi", X2_NS_CSI)
	       != NULL;
}

X2CsiState
x2_csi_wanted(gboolean idle, gboolean away)
{
	return (idle || away) ? X2_CSI_INACTIVE : X2_CSI_ACTIVE;
}

X2CsiState
x2_csi_decide(X2CsiState last, gboolean new_stream, X2CsiState wanted)
{
	g_return_val_if_fail(wanted == X2_CSI_ACTIVE ||
	                     wanted == X2_CSI_INACTIVE, X2_CSI_NONE);

	/* fresh session: the server starts active */
	if (last == X2_CSI_NONE)
		return wanted == X2_CSI_INACTIVE ? X2_CSI_INACTIVE : X2_CSI_NONE;
	/* resumed session: re-assert, whatever the server kept */
	if (new_stream)
		return wanted;
	return wanted != last ? wanted : X2_CSI_NONE;
}

const char *
x2_csi_element(X2CsiState state)
{
	switch (state) {
	case X2_CSI_ACTIVE:
		return "<active xmlns='urn:xmpp:csi:0'/>";
	case X2_CSI_INACTIVE:
		return "<inactive xmlns='urn:xmpp:csi:0'/>";
	case X2_CSI_NONE:
	default:
		return NULL;
	}
}
