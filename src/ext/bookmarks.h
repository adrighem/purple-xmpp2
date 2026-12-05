/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks.h Room bookmark sync (ARCHITECTURE 7.11, M14.2)
 *
 * bookmarks.c        the module: hooks, blist signals, applying what the
 *                    server says, reconciling the buddy list, notifications
 * bookmarks_net.c    the wire: first fetch, publish, retract (both formats)
 * bookmarks_blist.c  the buddy list side: find, create, update, remove
 *                    chat nodes, read a chat back as a bookmark
 */
#ifndef XMPP2_EXT_BOOKMARKS_H_
#define XMPP2_EXT_BOOKMARKS_H_

#include <glib.h>
#include "account.h"
#include "blist.h"

#include "core/bookmarks.h"

#define X2_BM_DEBUG "xmpp2-bookmarks"

/* Account options */
#define X2_BM_OPT_SYNC "bookmarks_sync"
#define X2_BM_OPT_GROUP "bookmarks_group"
#define X2_BM_DEFAULT_GROUP "Bookmarks"

/* Blist node setting: the node is a synced bookmark; the server removing
 * the bookmark removes the node.  Set on nodes the sync created and on
 * nodes it published. */
#define X2_BM_SETTING_SYNCED "xmpp2-bookmark"
/* Pidgin's own per-chat auto-join flag (gtkblist.c) */
#define X2_BM_SETTING_AUTOJOIN "gtk-autojoin"

/** The chat of @a acct for room JID @a jid (normalized), or NULL. */
PurpleChat *x2_bm_find_chat(PurpleAccount *acct, const char *jid);

/** All chats of @a acct (PurpleChat *); free the list, not the chats. */
GList *x2_bm_local_chats(PurpleAccount *acct);

/** The room JID of a chat (normalized, g_free), or NULL if it has none. */
char *x2_bm_chat_jid(PurpleChat *chat);

/** The chat as a bookmark (x2_bookmark_free), or NULL without a room JID. */
X2Bookmark *x2_bm_from_chat(PurpleChat *chat);

/**
 * Makes the chat of @a bm match it: creates a chat in the configured group
 * (marked as synced) or updates the existing one.  Fields the bookmark does
 * not carry are left alone; autojoin always follows the bookmark.  Returns
 * the chat, NULL if the bookmark does not name a usable room.
 */
PurpleChat *x2_bm_apply(PurpleAccount *acct, const X2Bookmark *bm);

gboolean x2_bm_is_synced(PurpleChat *chat);
void x2_bm_mark_synced(PurpleChat *chat);
void x2_bm_remove(PurpleChat *chat);

#endif /* XMPP2_EXT_BOOKMARKS_H_ */
