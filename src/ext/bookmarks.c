/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks.c Room bookmark sync: XEP-0402, XEP-0048 fallback (7.11, M14.2)
 *
 * The buddy list chats of the account are the bookmarks.  At session_ready
 * the server's bookmarks are fetched (PEP node urn:xmpp:bookmarks:1, or the
 * private XML storage when the server has no PEP or no bookmarks node and
 * holds old bookmarks there) and applied to the buddy list, joining the
 * auto-join rooms.  After that, chat nodes added, aliased or removed (libpurple
 * blist signals) and changed fields (a 30 s comparison, since libpurple has
 * no signal for node settings such as Pidgin's auto-join flag) are published,
 * and PEP notifications of our own account update the list live.
 *
 * `known` is the server's state as far as we know it: what we fetched,
 * were notified of, or published.  Publishing means "local differs from
 * known", so a notification that echoes our own publish changes nothing.
 * Only data from our own bare JID is accepted.
 */
#include "xmpp2_internal.h"

#include "accountopt.h"
#include "blist.h"
#include "debug.h"
#include "eventloop.h"
#include "server.h"
#include "signals.h"

#include "core/bookmarks.h"
#include "core/jid.h"
#include "ext/bookmarks.h"
#include "ext/bookmarks_priv.h"
#include "ext/ext.h"
#include "iq.h"
#include "jutil.h"
#include "namespaces.h"
#include "pep.h"

extern const X2Ext x2_ext_bookmarks;

static int signal_handle;
static gboolean signals_connected;

BmState *
x2_bm_state(JabberStream *js)
{
	return (js != NULL && js->x2 != NULL) ?
	       x2_ext_get_priv(js, &x2_ext_bookmarks) : NULL;
}

PurpleAccount *
x2_bm_account(BmState *st)
{
	return purple_connection_get_account(st->js->gc);
}

/* ---- the buddy list as the server's mirror ---- */

static void
join_if_needed(BmState *st, PurpleChat *chat)
{
	char *jid = x2_bm_chat_jid(chat);

	if (jid != NULL && st->js->chats != NULL &&
	    g_hash_table_lookup(st->js->chats, jid) == NULL) {
		purple_debug_info(X2_BM_DEBUG, "auto-joining %s\n", jid);
		serv_join_chat(st->js->gc, purple_chat_get_components(chat));
	}
	g_free(jid);
}

typedef enum { BM_JOIN_NEW, BM_JOIN_ALL } JoinPolicy;

/* A bookmark from the server: update the list, remember it, auto-join */
static void
apply_remote(BmState *st, const X2Bookmark *bm, JoinPolicy policy)
{
	const X2Bookmark *old = g_hash_table_lookup(st->known, bm->jid);
	gboolean join = bm->autojoin &&
		(policy == BM_JOIN_ALL || old == NULL || !old->autojoin);
	PurpleChat *chat;

	st->applying++;
	chat = x2_bm_apply(x2_bm_account(st), bm);
	st->applying--;
	if (chat == NULL)
		return;
	g_hash_table_replace(st->known, g_strdup(bm->jid), x2_bookmark_dup(bm));
	if (join)
		join_if_needed(st, chat);
}

static void
remove_remote(BmState *st, const char *jid)
{
	PurpleChat *chat;

	if (!g_hash_table_remove(st->known, jid))
		return;
	chat = x2_bm_find_chat(x2_bm_account(st), jid);
	if (chat != NULL && x2_bm_is_synced(chat)) {
		purple_debug_info(X2_BM_DEBUG, "bookmark %s was removed\n", jid);
		st->applying++;
		x2_bm_remove(chat);
		st->applying--;
	}
}

/* ---- sending ---- */

/* Publishes what differs between the buddy list and `known` */
static void
reconcile(BmState *st)
{
	GList *l, *chats;

	if (!st->synced || st->applying > 0)
		return;
	chats = x2_bm_local_chats(x2_bm_account(st));
	for (l = chats; l != NULL; l = l->next) {
		X2Bookmark *bm = x2_bm_from_chat(l->data);
		const X2Bookmark *k;

		if (bm == NULL)
			continue;
		k = g_hash_table_lookup(st->known, bm->jid);
		/* A password is never sent that the server did not have: a
		 * bookmark is readable by the account's PEP whitelist (or by
		 * the private storage) and is stored in the clear.  What the
		 * server holds stays as it is; a local password stays local. */
		x2_bookmark_limit_password(bm, k);
		if (k == NULL || !x2_bookmark_equal(bm, k))
			x2_bm_publish(st, bm);
		x2_bookmark_free(bm);
	}
	g_list_free(chats);
}

static gboolean
reconcile_cb(gpointer data)
{
	BmState *st = data;

	st->reconcile_timer = 0;
	reconcile(st);
	return FALSE;
}

static gboolean
poll_cb(gpointer data)
{
	reconcile(data);
	return TRUE;
}

static void
stop_timers(BmState *st)
{
	if (st->reconcile_timer != 0)
		purple_timeout_remove(st->reconcile_timer);
	if (st->poll_timer != 0)
		purple_timeout_remove(st->poll_timer);
	st->reconcile_timer = st->poll_timer = 0;
}

/* ---- the first fetch ---- */

void
x2_bm_initial_apply(BmState *st, GList *list)
{
	GList *l, *chats;
	GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);

	for (l = list; l != NULL; l = l->next) {
		g_hash_table_add(seen, ((X2Bookmark *)l->data)->jid);
		apply_remote(st, l->data, BM_JOIN_ALL);
	}
	/* chats this sync created whose bookmark is gone: removed elsewhere */
	chats = x2_bm_local_chats(x2_bm_account(st));
	for (l = chats; l != NULL; l = l->next) {
		char *jid = x2_bm_chat_jid(l->data);

		if (jid != NULL && x2_bm_is_synced(l->data) &&
		    !g_hash_table_contains(seen, jid)) {
			purple_debug_info(X2_BM_DEBUG, "bookmark %s is gone, "
			                  "removing the chat\n", jid);
			st->applying++;
			x2_bm_remove(l->data);
			st->applying--;
		}
		g_free(jid);
	}
	g_list_free(chats);
	g_hash_table_destroy(seen);

	st->synced = TRUE;
	st->poll_timer = purple_timeout_add_seconds(BM_POLL_SECS, poll_cb, st);
	purple_debug_info(X2_BM_DEBUG, "synced %u bookmarks (%s)\n",
	                  g_list_length(list),
	                  st->mode == BM_MODE_PEP ? "XEP-0402" : "XEP-0048");
	reconcile(st);
}

/* ---- notifications ---- */

static void
event_cb(JabberStream *js, const char *from, xmlnode *items)
{
	BmState *st = x2_bm_state(js);
	GList *list, *retracted = NULL, *l;
	char *own;
	gboolean ours;

	if (st == NULL || st->mode != BM_MODE_PEP || !st->synced)
		return;
	/* Only our own account's PEP service speaks for our bookmarks.  pep.c
	 * hands the handler the bare JID of the sender (the resource is cut
	 * off before), so this compares bare JIDs; the server, not the
	 * sender, decides what the "from" of a message to us is, and a
	 * message from one of our own resources is the same account. */
	own = jabber_id_get_bare_jid(js->user);
	ours = from != NULL && x2_jid_same_bare(from, own);
	g_free(own);
	if (!ours) {
		purple_debug_warning(X2_BM_DEBUG, "ignoring bookmark event from "
		                     "%s\n", from ? from : "(none)");
		return;
	}
	list = x2_bookmarks_parse_items(items, &retracted);
	for (l = list; l != NULL; l = l->next)
		apply_remote(st, l->data, BM_JOIN_NEW);
	for (l = retracted; l != NULL; l = l->next)
		remove_remote(st, l->data);
	x2_bookmarks_free(list);
	g_list_free_full(retracted, g_free);
}

/* ---- blist signals ---- */

static BmState *
state_of_node(PurpleBlistNode *node)
{
	PurpleAccount *acct;
	PurpleConnection *gc;

	if (!PURPLE_BLIST_NODE_IS_CHAT(node))
		return NULL;
	acct = purple_chat_get_account((PurpleChat *)node);
	if (acct == NULL ||
	    !purple_strequal(purple_account_get_protocol_id(acct), XMPP2_PRPL_ID))
		return NULL;
	gc = purple_account_get_connection(acct);
	if (gc == NULL || !PURPLE_CONNECTION_IS_CONNECTED(gc))
		return NULL;
	return x2_bm_state(purple_connection_get_protocol_data(gc));
}

static void
node_changed_cb(PurpleBlistNode *node)
{
	BmState *st = state_of_node(node);

	if (st == NULL || !st->synced || st->applying > 0 ||
	    st->reconcile_timer != 0)
		return;
	/* the node is still being filled in (Pidgin sets auto-join after it
	 * adds the chat): publish once the burst is over */
	st->reconcile_timer = purple_timeout_add_seconds(BM_SETTLE_SECS,
	                                                 reconcile_cb, st);
}

static void
node_aliased_cb(PurpleBlistNode *node, const char *old_alias)
{
	node_changed_cb(node);
}

static void
node_removed_cb(PurpleBlistNode *node)
{
	BmState *st = state_of_node(node);
	char *jid;

	if (st == NULL || !st->synced || st->applying > 0)
		return;
	/* deleting the account removes its chats too: not a bookmark removal */
	if (g_list_find(purple_accounts_get_all(),
	                purple_chat_get_account((PurpleChat *)node)) == NULL)
		return;
	jid = x2_bm_chat_jid((PurpleChat *)node);
	if (jid != NULL && g_hash_table_contains(st->known, jid))
		x2_bm_retract(st, jid);
	g_free(jid);
}

/* libpurple may load the prpl before the blist registers its signals */
static void
connect_signals(void)
{
	void *h = purple_blist_get_handle();

	if (signals_connected || h == NULL)
		return;
	if (purple_signal_connect(h, "blist-node-added", &signal_handle,
	                          PURPLE_CALLBACK(node_changed_cb), NULL) == 0 ||
	    purple_signal_connect(h, "blist-node-aliased", &signal_handle,
	                          PURPLE_CALLBACK(node_aliased_cb), NULL) == 0 ||
	    purple_signal_connect(h, "blist-node-removed", &signal_handle,
	                          PURPLE_CALLBACK(node_removed_cb), NULL) == 0) {
		purple_debug_error(X2_BM_DEBUG, "cannot connect to the blist\n");
		purple_signals_disconnect_by_handle(&signal_handle);
		return;
	}
	signals_connected = TRUE;
}

/* ---- hooks ---- */

static void
bookmarks_plugin_init(PurplePlugin *plugin)
{
	/* also announces urn:xmpp:bookmarks:1+notify in the caps */
	jabber_pep_register_handler(X2_NS_BOOKMARKS, event_cb);
}

static void
bookmarks_plugin_uninit(PurplePlugin *plugin)
{
	if (signals_connected)
		purple_signals_disconnect_by_handle(&signal_handle);
	signals_connected = FALSE;
}

static void
bookmarks_account_options(GList **opts)
{
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Sync room bookmarks with the server"), X2_BM_OPT_SYNC, TRUE));
	*opts = g_list_append(*opts, purple_account_option_string_new(
		_("Put synced room bookmarks in this group"), X2_BM_OPT_GROUP,
		X2_BM_DEFAULT_GROUP));
}

static void
free_bookmark(gpointer b)
{
	x2_bookmark_free(b);
}

static void
bookmarks_stream_new(JabberStream *js)
{
	BmState *st = g_new0(BmState, 1);

	connect_signals();
	st->js = js;
	st->known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                  free_bookmark);
	st->pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    g_free);
	x2_ext_set_priv(js, &x2_ext_bookmarks, st);
}

/* The account's disco#info (our bare JID) says whether it has PEP (Prosody
 * names it there, not on the domain) and converts between the formats. */
static void
bookmarks_server_info(JabberStream *js, const char *from, xmlnode *query)
{
	BmState *st = x2_bm_state(js);
	char *own = jabber_id_get_bare_jid(js->user);
	xmlnode *c;

	if (st != NULL && purple_strequal(from, own)) {
		for (c = xmlnode_get_child(query, "identity"); c != NULL;
		     c = xmlnode_get_next_twin(c))
			if (purple_strequal(xmlnode_get_attrib(c, "category"),
			                    "pubsub") &&
			    purple_strequal(xmlnode_get_attrib(c, "type"), "pep"))
				st->pep = TRUE;
		for (c = xmlnode_get_child(query, "feature"); c != NULL;
		     c = xmlnode_get_next_twin(c)) {
			const char *var = xmlnode_get_attrib(c, "var");

			if (purple_strequal(var, X2_NS_BOOKMARKS_COMPAT) ||
			    purple_strequal(var, X2_NS_BOOKMARKS_COMPAT "-pep"))
				st->compat = st->pep = TRUE;
		}
	}
	g_free(own);
}

static void
bookmarks_session_ready(JabberStream *js)
{
	BmState *st = x2_bm_state(js);

	if (st == NULL || st->started || !signals_connected ||
	    !purple_account_get_bool(x2_bm_account(st), X2_BM_OPT_SYNC, TRUE))
		return;
	st->started = TRUE;
	x2_bm_fetch(st);
}

static void
bookmarks_stream_closing(JabberStream *js)
{
	BmState *st = x2_bm_state(js);

	if (st == NULL)
		return;
	stop_timers(st);
	/* what changed since the last comparison still goes out */
	if (g_list_find(purple_accounts_get_all(), x2_bm_account(st)) != NULL)
		reconcile(st);
}

static void
bookmarks_stream_free(JabberStream *js)
{
	BmState *st = x2_bm_state(js);

	if (st == NULL)
		return;
	stop_timers(st);
	g_hash_table_destroy(st->known);
	g_hash_table_destroy(st->pending);
	if (st->legacy != NULL)
		xmlnode_free(st->legacy);
	g_free(st);
	x2_ext_set_priv(js, &x2_ext_bookmarks, NULL);
}

const X2Ext x2_ext_bookmarks = {
	.name = "bookmarks",
	.plugin_init = bookmarks_plugin_init,
	.plugin_uninit = bookmarks_plugin_uninit,
	.account_options = bookmarks_account_options,
	.stream_new = bookmarks_stream_new,
	.stream_free = bookmarks_stream_free,
	.server_info = bookmarks_server_info,
	.session_ready = bookmarks_session_ready,
	.stream_closing = bookmarks_stream_closing,
};
