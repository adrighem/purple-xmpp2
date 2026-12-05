/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks_blist.c Room bookmarks on the buddy list (ARCHITECTURE 7.11)
 *
 * A bookmark is a PurpleChat of the account: components room, server,
 * handle (nick) and password, the chat alias as the name, and Pidgin's
 * "gtk-autojoin" node setting.  Nothing here talks to the server.
 */
#include "xmpp2_internal.h"

#include "blist.h"
#include "debug.h"

#include "core/bookmarks.h"
#include "ext/bookmarks.h"
#include "jutil.h"

static const char *
comp(PurpleChat *chat, const char *key)
{
	return g_hash_table_lookup(purple_chat_get_components(chat), key);
}

char *
x2_bm_chat_jid(PurpleChat *chat)
{
	const char *room = comp(chat, "room"), *server = comp(chat, "server");
	char *raw, *jid;

	if (room == NULL || server == NULL)
		return NULL;
	raw = g_strdup_printf("%s@%s", room, server);
	jid = x2_bookmark_normalize_jid(raw);
	g_free(raw);
	return jid;
}

GList *
x2_bm_local_chats(PurpleAccount *acct)
{
	GList *out = NULL;
	PurpleBlistNode *g, *n;

	for (g = purple_blist_get_root(); g != NULL; g = g->next)
		for (n = g->child; n != NULL; n = n->next)
			if (PURPLE_BLIST_NODE_IS_CHAT(n) &&
			    purple_chat_get_account((PurpleChat *)n) == acct)
				out = g_list_prepend(out, n);
	return g_list_reverse(out);
}

PurpleChat *
x2_bm_find_chat(PurpleAccount *acct, const char *jid)
{
	GList *l, *chats = x2_bm_local_chats(acct);
	PurpleChat *found = NULL;

	for (l = chats; l != NULL && found == NULL; l = l->next) {
		char *cj = x2_bm_chat_jid(l->data);

		if (g_strcmp0(cj, jid) == 0)
			found = l->data;
		g_free(cj);
	}
	g_list_free(chats);
	return found;
}

X2Bookmark *
x2_bm_from_chat(PurpleChat *chat)
{
	char *jid = x2_bm_chat_jid(chat);
	X2Bookmark *b;

	if (jid == NULL)
		return NULL;
	b = x2_bookmark_new(jid);
	g_free(jid);
	if (chat->alias != NULL && *chat->alias != '\0')
		b->name = g_strdup(chat->alias);
	if (comp(chat, "handle") != NULL && *comp(chat, "handle") != '\0')
		b->nick = g_strdup(comp(chat, "handle"));
	if (comp(chat, "password") != NULL && *comp(chat, "password") != '\0')
		b->password = g_strdup(comp(chat, "password"));
	b->autojoin = purple_blist_node_get_bool((PurpleBlistNode *)chat,
	                                         X2_BM_SETTING_AUTOJOIN);
	return b;
}

gboolean
x2_bm_is_synced(PurpleChat *chat)
{
	return purple_blist_node_get_bool((PurpleBlistNode *)chat,
	                                  X2_BM_SETTING_SYNCED);
}

void
x2_bm_mark_synced(PurpleChat *chat)
{
	purple_blist_node_set_bool((PurpleBlistNode *)chat,
	                           X2_BM_SETTING_SYNCED, TRUE);
}

void
x2_bm_remove(PurpleChat *chat)
{
	purple_blist_remove_chat(chat);
}

static PurpleGroup *
target_group(PurpleAccount *acct)
{
	const char *name = purple_account_get_string(acct, X2_BM_OPT_GROUP,
	                                             X2_BM_DEFAULT_GROUP);
	PurpleGroup *group;

	if (name == NULL || *name == '\0')
		name = X2_BM_DEFAULT_GROUP;
	group = purple_find_group(name);
	if (group == NULL) {
		group = purple_group_new(name);
		purple_blist_add_group(group, NULL);
	}
	return group;
}

/* Sets or leaves a component; TRUE if it changed */
static gboolean
set_comp(PurpleChat *chat, const char *key, const char *value)
{
	if (value == NULL || *value == '\0' || g_strcmp0(comp(chat, key), value) == 0)
		return FALSE;
	g_hash_table_replace(purple_chat_get_components(chat), g_strdup(key),
	                     g_strdup(value));
	return TRUE;
}

/* The room, server and nick must be acceptable to the join code */
static gboolean
usable(const X2Bookmark *bm, char **room, char **server)
{
	const char *at = strchr(bm->jid, '@');

	*room = g_strndup(bm->jid, at - bm->jid);
	*server = g_strdup(at + 1);
	if (jabber_nodeprep_validate(*room) && jabber_domain_validate(*server) &&
	    (bm->nick == NULL || jabber_resourceprep_validate(bm->nick)))
		return TRUE;
	purple_debug_warning(X2_BM_DEBUG, "bookmark %s is not a usable room\n",
	                     bm->jid);
	g_free(*room);
	g_free(*server);
	return FALSE;
}

PurpleChat *
x2_bm_apply(PurpleAccount *acct, const X2Bookmark *bm)
{
	char *room, *server;
	PurpleChat *chat = x2_bm_find_chat(acct, bm->jid);
	PurpleBlistNode *node;

	if (!usable(bm, &room, &server))
		return NULL;

	if (chat == NULL) {
		GHashTable *comps = g_hash_table_new_full(g_str_hash,
			g_str_equal, g_free, g_free);

		g_hash_table_insert(comps, g_strdup("room"), room);
		g_hash_table_insert(comps, g_strdup("server"), server);
		if (bm->nick != NULL)
			g_hash_table_insert(comps, g_strdup("handle"),
			                    g_strdup(bm->nick));
		if (bm->password != NULL)
			g_hash_table_insert(comps, g_strdup("password"),
			                    g_strdup(bm->password));
		chat = purple_chat_new(acct, bm->name, comps);
		purple_blist_add_chat(chat, target_group(acct), NULL);
		x2_bm_mark_synced(chat);
		purple_debug_info(X2_BM_DEBUG, "added chat %s\n", bm->jid);
	} else {
		gboolean changed = FALSE;

		g_free(room);
		g_free(server);
		changed |= set_comp(chat, "handle", bm->nick);
		changed |= set_comp(chat, "password", bm->password);
		if (bm->name != NULL && g_strcmp0(chat->alias, bm->name) != 0)
			purple_blist_alias_chat(chat, bm->name);
		if (changed)
			purple_blist_schedule_save();
	}

	node = (PurpleBlistNode *)chat;
	if (purple_blist_node_get_bool(node, X2_BM_SETTING_AUTOJOIN) !=
	    bm->autojoin)
		purple_blist_node_set_bool(node, X2_BM_SETTING_AUTOJOIN,
		                           bm->autojoin);
	return chat;
}
