/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file csi.c XEP-0352 client state indication (libpurple glue)
 *
 * When our server lists <csi xmlns='urn:xmpp:csi:0'/> in its stream
 * features, tells it <inactive/> while the account is idle or away
 * (away or extended away status) and <active/> when the user is back, so
 * the server can hold back presence and chat-state noise (Prosody
 * mod_csi_simple).  Decisions are core/csi.c; the presence_update hook
 * runs on every status or idle change and after a XEP-0198 resumption,
 * which re-asserts the state.  The elements are nonzas: sent raw, not
 * counted by stream management.  ARCHITECTURE 7.23.
 */
#include "xmpp2_internal.h"

#include "accountopt.h"
#include "debug.h"
#include "status.h"

#include "core/csi.h"
#include "ext/ext.h"

#define X2_DBG "xmpp2-csi"
#define OPT_CSI "csi"

typedef struct {
	gboolean supported;   /* the server listed the stream feature */
	X2CsiState last;      /* last state sent in this session */
	char *stream_id;      /* stream of the last decision */
} CsiState;

extern const X2Ext x2_ext_csi;

static CsiState *
state_get(JabberStream *js)
{
	return x2_ext_get_priv(js, &x2_ext_csi);
}

static void
csi_stream_new(JabberStream *js)
{
	x2_ext_set_priv(js, &x2_ext_csi, g_new0(CsiState, 1));
}

static void
csi_stream_free(JabberStream *js)
{
	CsiState *st = state_get(js);

	if (st != NULL) {
		g_free(st->stream_id);
		g_free(st);
	}
	x2_ext_set_priv(js, &x2_ext_csi, NULL);
}

static void
csi_account_options(GList **opts)
{
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Tell the server when idle (save bandwidth)"), OPT_CSI, TRUE));
}

static void
csi_stream_features(JabberStream *js, xmlnode *features)
{
	CsiState *st = state_get(js);

	if (st == NULL)
		return;
	/* judged afresh by every features element: what an unprotected
	 * stream said before TLS must not stay set (ARCHITECTURE 7.23) */
	st->supported = x2_csi_features_offer(features);
	if (st->supported)
		purple_debug_info(X2_DBG, "server offers client state "
		                  "indication\n");
}

static gboolean
user_away(PurpleAccount *account)
{
	PurpleStatus *status = purple_presence_get_active_status(
		purple_account_get_presence(account));
	PurpleStatusPrimitive prim;

	if (status == NULL)
		return FALSE;
	prim = purple_status_type_get_primitive(purple_status_get_type(status));
	return prim == PURPLE_STATUS_AWAY || prim == PURPLE_STATUS_EXTENDED_AWAY;
}

static void
csi_presence_update(JabberStream *js)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	CsiState *st = state_get(js);
	X2CsiState wanted, send;
	gboolean new_stream;

	if (st == NULL || !st->supported ||
	    !purple_account_get_bool(account, OPT_CSI, TRUE))
		return;

	wanted = x2_csi_wanted(js->idle != 0, user_away(account));
	new_stream = st->last != X2_CSI_NONE &&
	             !purple_strequal(st->stream_id, js->stream_id);
	send = x2_csi_decide(st->last, new_stream, wanted);
	g_free(st->stream_id);
	st->stream_id = g_strdup(js->stream_id);
	if (send == X2_CSI_NONE)
		return;

	jabber_send_raw(js, x2_csi_element(send), -1);
	st->last = send;
	purple_debug_info(X2_DBG, "sent %s%s\n",
	                  send == X2_CSI_INACTIVE ? "inactive" : "active",
	                  new_stream ? " (resumed stream)" : "");
}

const X2Ext x2_ext_csi = {
	.name = "csi",
	.account_options = csi_account_options,
	.stream_new = csi_stream_new,
	.stream_free = csi_stream_free,
	.stream_features = csi_stream_features,
	.presence_update = csi_presence_update,
};
