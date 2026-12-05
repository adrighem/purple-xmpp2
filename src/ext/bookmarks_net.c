/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks_net.c Room bookmarks on the wire (7.11, M14.2)
 *
 * The first fetch (PEP node urn:xmpp:bookmarks:1, or the XEP-0048 private
 * storage), and the publish and retract IQs of both formats.  Answers are
 * accepted from our own bare JID only.
 */
#include "xmpp2_internal.h"

#include "debug.h"

#include "core/bookmarks.h"
#include "ext/bookmarks.h"
#include "ext/bookmarks_priv.h"
#include "iq.h"
#include "jutil.h"
#include "namespaces.h"

#define NS_PUBSUB "http://jabber.org/protocol/pubsub"

/* The condition of an error IQ ("item-not-found"), g_free, or NULL */
static char *
error_condition(xmlnode *packet)
{
	xmlnode *error = xmlnode_get_child(packet, "error"), *c;

	for (c = error ? error->child : NULL; c != NULL; c = c->next)
		if (c->type == XMLNODE_TYPE_TAG &&
		    purple_strequal(xmlnode_get_namespace(c), NS_XMPP_STANZAS) &&
		    !purple_strequal(c->name, "text"))
			return g_strdup(c->name);
	return NULL;
}

static gboolean
is_own(JabberStream *js, const char *from)
{
	char *own = jabber_id_get_bare_jid(js->user);
	gboolean ok = from == NULL || purple_strequal(from, own);

	g_free(own);
	return ok;
}

static void
publish_cb(JabberStream *js, const char *from, JabberIqType type,
           const char *id, xmlnode *packet, gpointer data)
{
	BmState *st = x2_bm_state(js);
	char *jid;

	if (st == NULL)
		return;
	jid = g_hash_table_lookup(st->pending, id) ?
	      g_strdup(g_hash_table_lookup(st->pending, id)) : NULL;
	g_hash_table_remove(st->pending, id);
	if (type == JABBER_IQ_RESULT) {
		PurpleChat *chat = jid ? x2_bm_find_chat(x2_bm_account(st), jid) : NULL;

		/* it has a bookmark now: the server dropping it drops the chat */
		if (chat != NULL)
			x2_bm_mark_synced(chat);
	} else {
		char *cond = error_condition(packet);

		purple_debug_warning(X2_BM_DEBUG, "publish of %s failed (%s)\n",
		                     jid ? jid : "?", cond ? cond : "no condition");
		g_free(cond);
		st->errors++;
		if (jid != NULL)
			g_hash_table_remove(st->known, jid);
	}
	g_free(jid);
}

static void
send_iq(BmState *st, JabberIq *iq, const char *jid)
{
	if (jid != NULL)
		g_hash_table_insert(st->pending, g_strdup(iq->id), g_strdup(jid));
	jabber_iq_set_callback(iq, publish_cb, NULL);
	jabber_iq_send(iq);
}

static void
send_legacy(BmState *st, const char *jid)
{
	JabberIq *iq = jabber_iq_new_query(st->js, JABBER_IQ_SET, X2_NS_PRIVATE);

	xmlnode_insert_child(xmlnode_get_child(iq->node, "query"),
	                     xmlnode_copy(st->legacy));
	send_iq(st, iq, jid);
}

void
x2_bm_publish(BmState *st, X2Bookmark *bm)
{
	const X2Bookmark *old = g_hash_table_lookup(st->known, bm->jid);
	JabberIq *iq;
	xmlnode *pubsub, *pub;

	if (st->errors >= BM_MAX_ERRORS)
		return;
	if (bm->raw == NULL && old != NULL && old->raw != NULL)
		bm->raw = xmlnode_copy(old->raw);
	purple_debug_info(X2_BM_DEBUG, "publishing %s\n", bm->jid);

	if (st->mode == BM_MODE_LEGACY) {
		x2_bookmark_storage_set(st->legacy, bm);
		send_legacy(st, bm->jid);
	} else {
		iq = jabber_iq_new(st->js, JABBER_IQ_SET);
		pubsub = xmlnode_new_child(iq->node, "pubsub");
		xmlnode_set_namespace(pubsub, NS_PUBSUB);
		pub = xmlnode_new_child(pubsub, "publish");
		xmlnode_set_attrib(pub, "node", X2_NS_BOOKMARKS);
		xmlnode_insert_child(pub, x2_bookmark_build_item(bm));
		xmlnode_insert_child(pubsub, x2_bookmark_publish_options());
		send_iq(st, iq, bm->jid);
	}
	g_hash_table_replace(st->known, g_strdup(bm->jid), x2_bookmark_dup(bm));
}

void
x2_bm_retract(BmState *st, const char *jid)
{
	JabberIq *iq;
	xmlnode *pubsub, *r;

	if (st->errors >= BM_MAX_ERRORS)
		return;
	purple_debug_info(X2_BM_DEBUG, "retracting %s\n", jid);
	g_hash_table_remove(st->known, jid);
	if (st->mode == BM_MODE_LEGACY) {
		x2_bookmark_storage_remove(st->legacy, jid);
		send_legacy(st, NULL);
		return;
	}
	iq = jabber_iq_new(st->js, JABBER_IQ_SET);
	pubsub = xmlnode_new_child(iq->node, "pubsub");
	xmlnode_set_namespace(pubsub, NS_PUBSUB);
	r = xmlnode_new_child(pubsub, "retract");
	xmlnode_set_attrib(r, "node", X2_NS_BOOKMARKS);
	xmlnode_set_attrib(r, "notify", "true");
	xmlnode_set_attrib(xmlnode_new_child(r, "item"), "id", jid);
	send_iq(st, iq, NULL);
}

static void
legacy_cb(JabberStream *js, const char *from, JabberIqType type,
          const char *id, xmlnode *packet, gpointer data)
{
	BmState *st = x2_bm_state(js);
	gboolean probe = GPOINTER_TO_INT(data);
	xmlnode *query = NULL, *storage = NULL;
	GList *list = NULL;

	if (st == NULL)
		return;
	if (type == JABBER_IQ_RESULT && is_own(js, from)) {
		query = xmlnode_get_child_with_namespace(packet, "query",
		                                         X2_NS_PRIVATE);
		storage = query ? xmlnode_get_child_with_namespace(query,
			"storage", X2_NS_BOOKMARKS_LEGACY) : NULL;
	}
	if (storage != NULL)
		list = x2_bookmarks_parse_storage(storage);

	if (probe && list == NULL) {
		/* old storage is empty too: the PEP node is the place */
		st->mode = BM_MODE_PEP;
	} else if (query != NULL || storage != NULL) {
		st->mode = BM_MODE_LEGACY;
	} else {
		purple_debug_info(X2_BM_DEBUG, "no bookmark storage on the "
		                  "server, not syncing\n");
		st->mode = BM_MODE_NONE;
		return;
	}
	if (st->mode == BM_MODE_LEGACY) {
		st->legacy = storage ? xmlnode_copy(storage) : xmlnode_new("storage");
		xmlnode_set_namespace(st->legacy, X2_NS_BOOKMARKS_LEGACY);
	}
	x2_bm_initial_apply(st, list);
	x2_bookmarks_free(list);
}

static void
fetch_legacy(BmState *st, gboolean probe)
{
	JabberIq *iq = jabber_iq_new_query(st->js, JABBER_IQ_GET, X2_NS_PRIVATE);
	xmlnode *s = xmlnode_new_child(xmlnode_get_child(iq->node, "query"),
	                               "storage");

	xmlnode_set_namespace(s, X2_NS_BOOKMARKS_LEGACY);
	jabber_iq_set_callback(iq, legacy_cb, GINT_TO_POINTER(probe));
	jabber_iq_send(iq);
}

static void
pep_cb(JabberStream *js, const char *from, JabberIqType type, const char *id,
       xmlnode *packet, gpointer data)
{
	BmState *st = x2_bm_state(js);
	xmlnode *pubsub, *items = NULL;
	GList *list;

	if (st == NULL)
		return;
	if (!is_own(js, from)) {
		purple_debug_warning(X2_BM_DEBUG, "bookmarks answered by %s, "
		                     "not syncing\n", from);
		st->mode = BM_MODE_NONE;
		return;
	}
	if (type == JABBER_IQ_RESULT) {
		pubsub = xmlnode_get_child_with_namespace(packet, "pubsub",
		                                          NS_PUBSUB);
		items = pubsub ? xmlnode_get_child(pubsub, "items") : NULL;
		st->mode = BM_MODE_PEP;
		list = items ? x2_bookmarks_parse_items(items, NULL) : NULL;
		x2_bm_initial_apply(st, list);
		x2_bookmarks_free(list);
		return;
	}
	{
		char *cond = error_condition(packet);
		gboolean empty = purple_strequal(cond, "item-not-found");

		g_free(cond);
		if (empty && st->compat) {
			st->mode = BM_MODE_PEP;
			x2_bm_initial_apply(st, NULL);
		} else
			/* no bookmarks node: look for XEP-0048 bookmarks, and
			 * use the PEP node if there are none */
			fetch_legacy(st, empty);
	}
}

static void
fetch_pep(BmState *st)
{
	JabberIq *iq = jabber_iq_new(st->js, JABBER_IQ_GET);
	xmlnode *pubsub = xmlnode_new_child(iq->node, "pubsub");
	xmlnode *items;

	xmlnode_set_namespace(pubsub, NS_PUBSUB);
	items = xmlnode_new_child(pubsub, "items");
	xmlnode_set_attrib(items, "node", X2_NS_BOOKMARKS);
	jabber_iq_set_callback(iq, pep_cb, NULL);
	jabber_iq_send(iq);
}

void
x2_bm_fetch(BmState *st)
{
	if (st->js->pep || st->pep)
		fetch_pep(st);
	else
		fetch_legacy(st, FALSE);
}
