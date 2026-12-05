/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */

/*
 * Room bookmark commands: chat nodes of the buddy list (what Pidgin shows
 * as saved chats). chat-add / chat-set / chat-remove act like the UI does
 * (add the node, then set Pidgin's "gtk-autojoin" flag on it);
 * expect-chat polls until a chat matches.
 */
#include <stdlib.h>
#include <string.h>

#include "harness.h"

#define AUTOJOIN "gtk-autojoin"
#define SYNCED "xmpp2-bookmark"

static PurpleChat *find_chat(const char *room)
{
	PurpleBlistNode *g, *n;

	for (g = purple_blist_get_root(); g; g = g->next)
		for (n = g->child; n; n = n->next) {
			PurpleChat *c = (PurpleChat *)n;
			GHashTable *comps;
			const char *r, *s;
			char *jid;
			gboolean same;

			if (!PURPLE_BLIST_NODE_IS_CHAT(n) ||
			    purple_chat_get_account(c) != account)
				continue;
			comps = purple_chat_get_components(c);
			r = g_hash_table_lookup(comps, "room");
			s = g_hash_table_lookup(comps, "server");
			if (!r || !s)
				continue;
			jid = g_strdup_printf("%s@%s", r, s);
			same = !g_ascii_strcasecmp(jid, room);
			g_free(jid);
			if (same)
				return c;
		}
	return NULL;
}

static const char *comp(PurpleChat *c, const char *key)
{
	return g_hash_table_lookup(purple_chat_get_components(c), key);
}

static void set_comp(PurpleChat *c, const char *key, const char *value)
{
	if (*value)
		g_hash_table_replace(purple_chat_get_components(c),
		                     g_strdup(key), g_strdup(value));
	else
		g_hash_table_remove(purple_chat_get_components(c), key);
}

/* Applies key=value words (alias nick password autojoin) to a chat */
static gboolean apply_words(PurpleChat *c, char **tok, int from)
{
	int i;

	for (i = from; tok[i]; i++) {
		char *eq = strchr(tok[i], '=');
		const char *v;

		if (!*tok[i])
			continue;
		if (!eq)
			return FALSE;
		*eq = '\0';
		v = eq + 1;
		if (!strcmp(tok[i], "alias"))
			purple_blist_alias_chat(c, *v ? v : NULL);
		else if (!strcmp(tok[i], "nick"))
			set_comp(c, "handle", v);
		else if (!strcmp(tok[i], "password"))
			set_comp(c, "password", v);
		else if (!strcmp(tok[i], "autojoin"))
			purple_blist_node_set_bool((PurpleBlistNode *)c, AUTOJOIN,
			                           atoi(v));
		else
			return FALSE;
	}
	return TRUE;
}

/* chat-add ROOM [NICK] [alias=] [password=] [autojoin=0|1] [group=NAME] */
void cmd_chat_add(const char *cmd, char *arg)
{
	char **tok = g_strsplit(arg, " ", -1);
	const char *group_name = "Chats";
	PurpleGroup *group;
	PurpleChat *c;
	GHashTable *comps;
	char *at;
	int i, w = 1;

	if (g_strv_length(tok) < 1 || !(at = strchr(tok[0], '@'))) {
		fail_now(cmd, "usage 'chat-add ROOM@SERVER [NICK] [alias=] [password=] [autojoin=] [group=]'");
		g_strfreev(tok);
		return;
	}
	comps = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_hash_table_insert(comps, g_strdup("room"), g_strndup(tok[0], at - tok[0]));
	g_hash_table_insert(comps, g_strdup("server"), g_strdup(at + 1));
	if (tok[1] && !strchr(tok[1], '=')) {
		g_hash_table_insert(comps, g_strdup("handle"), g_strdup(tok[1]));
		w = 2;
	}
	for (i = w; tok[i]; i++)
		if (g_str_has_prefix(tok[i], "group=")) {
			group_name = tok[i] + 6;
			*tok[i] = '\0';
		}
	group = purple_find_group(group_name);
	if (!group) {
		group = purple_group_new(group_name);
		purple_blist_add_group(group, NULL);
	}
	c = purple_chat_new(account, NULL, comps);
	purple_blist_add_chat(c, group, NULL);
	/* like Pidgin's Add Chat dialog: the flag comes after the node */
	if (!apply_words(c, tok, w)) {
		fail_now(cmd, "bad key=value");
		g_strfreev(tok);
		return;
	}
	g_strfreev(tok);
	continue_ok(cmd, arg);
}

/* chat-set ROOM key=value... (alias nick password autojoin) */
void cmd_chat_set(const char *cmd, char *arg)
{
	char **tok = g_strsplit(arg, " ", -1);
	PurpleChat *c = tok[0] ? find_chat(tok[0]) : NULL;

	if (!c || !apply_words(c, tok, 1)) {
		fail_now(cmd, "no such chat or bad key=value");
		g_strfreev(tok);
		return;
	}
	purple_blist_schedule_save();
	g_strfreev(tok);
	continue_ok(cmd, arg);
}

/* chat-remove ROOM: like "Remove" in the buddy list menu */
void cmd_chat_remove(const char *cmd, char *arg)
{
	PurpleChat *c = find_chat(arg);

	if (!c) {
		fail_now(cmd, "no such chat");
		return;
	}
	purple_blist_remove_chat(c);
	continue_ok(cmd, arg);
}

static char *want_room, *want_alias, *want_nick, *want_password, *want_group;
static int want_exists, want_autojoin, want_synced;

static gboolean differs(const char *want, const char *have)
{
	return want && g_strcmp0(want, have ? have : "");
}

static gboolean poll_chat(char **detail)
{
	PurpleChat *c = find_chat(want_room);

	if (!want_exists)
		return c == NULL;
	if (!c)
		return FALSE;
	if (differs(want_alias, c->alias) ||
	    differs(want_nick, comp(c, "handle")) ||
	    differs(want_password, comp(c, "password")))
		return FALSE;
	if (want_group && g_strcmp0(want_group,
	        purple_group_get_name(purple_chat_get_group(c))))
		return FALSE;
	if (want_autojoin >= 0 &&
	    purple_blist_node_get_bool((PurpleBlistNode *)c, AUTOJOIN) != want_autojoin)
		return FALSE;
	if (want_synced >= 0 &&
	    purple_blist_node_get_bool((PurpleBlistNode *)c, SYNCED) != want_synced)
		return FALSE;
	return TRUE;
}

/* expect-chat ROOM [exists=0|1] [alias=] [nick=] [password=] [autojoin=0|1]
 *             [synced=0|1] [group=] [timeout=SECS]; "alias=" means empty */
void cmd_expect_chat(const char *cmd, char *arg)
{
	char **tok = g_strsplit(arg, " ", -1);
	double secs = 10;
	int i;

	g_free(want_room);
	g_free(want_alias);
	g_free(want_nick);
	g_free(want_password);
	g_free(want_group);
	want_room = g_strdup(tok[0]);
	want_alias = want_nick = want_password = want_group = NULL;
	want_exists = 1;
	want_autojoin = want_synced = -1;
	for (i = 1; tok[i]; i++) {
		char *v = strchr(tok[i], '=');

		if (!v) {
			fail_now(cmd, "expected key=value");
			g_strfreev(tok);
			return;
		}
		*v++ = '\0';
		if (!strcmp(tok[i], "exists"))
			want_exists = atoi(v);
		else if (!strcmp(tok[i], "alias"))
			want_alias = g_strdup(v);
		else if (!strcmp(tok[i], "nick"))
			want_nick = g_strdup(v);
		else if (!strcmp(tok[i], "password"))
			want_password = g_strdup(v);
		else if (!strcmp(tok[i], "group"))
			want_group = g_strdup(v);
		else if (!strcmp(tok[i], "autojoin"))
			want_autojoin = atoi(v);
		else if (!strcmp(tok[i], "synced"))
			want_synced = atoi(v);
		else if (!strcmp(tok[i], "timeout"))
			secs = atof(v);
		else {
			fail_now(cmd, "unknown key");
			g_strfreev(tok);
			return;
		}
	}
	g_strfreev(tok);
	poll_arm(P_POLL, cmd, secs, poll_chat);
}
