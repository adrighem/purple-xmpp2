/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_show.c Writing the notices of ext/msgref.c into conversations
 *
 * libpurple cannot add a reaction to a line or delete a retracted one, so
 * every event is a system line in the conversation it belongs to.
 */
#include <string.h>

#include "xmpp2_internal.h"

#include "blist.h"
#include "conversation.h"
#include "debug.h"
#include "privacy.h"

#include "core/jid.h"
#include "core/msgref_parse.h"
#include "ext/msgref.h"
#include "jutil.h"

#define DBG "xmpp2-msgref"

static char *
raw_display_name(JabberStream *js, const X2Msg *m, const char *from)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	PurpleBuddy *buddy;
	JabberID *id;
	char *bare, *name;
	gboolean room = purple_strequal(xmlnode_get_attrib(m->msg, "type"),
	                                "groupchat");

	if (m->dir == X2_DIR_OUT && !room)
		return g_strdup(_("You"));
	if (from == NULL)
		return g_strdup(_("Somebody"));

	/* a nick in a room, a resource for a private message to an occupant */
	id = jabber_id_new(from);
	if (id != NULL && id->resource != NULL &&
	    (room || (m->peer != NULL && strchr(m->peer, '/') != NULL))) {
		name = g_strdup(id->resource);
		jabber_id_free(id);
		return name;
	}
	jabber_id_free(id);

	bare = x2_jid_bare(from);
	buddy = bare ? purple_find_buddy(account, bare) : NULL;
	name = g_strdup(buddy ? purple_buddy_get_alias(buddy)
	                      : (bare ? bare : from));
	g_free(bare);
	return name;
}

char *
x2_msgref_display_name(JabberStream *js, const X2Msg *m, const char *from)
{
	char *raw = raw_display_name(js, m, from);
	char *name = x2_msgref_clean_name(raw);

	g_free(raw);
	return name != NULL ? name : g_strdup(_("Somebody"));
}

void
x2_msgref_notice(JabberStream *js, const char *peer, gboolean groupchat,
                 time_t ts, gboolean delayed, const char *markup)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	PurpleMessageFlags flags = PURPLE_MESSAGE_SYSTEM |
	                           (delayed ? PURPLE_MESSAGE_DELAYED : 0);
	PurpleConversation *conv;
	char *bare;

	if (groupchat) {
		JabberID *id = jabber_id_new(peer);
		JabberChat *chat = id ? jabber_chat_find(js, id->node, id->domain)
		                      : NULL;

		jabber_id_free(id);
		if (chat == NULL || chat->conv == NULL) {
			/* only into the open room, as the MAM notices do */
			purple_debug_info(DBG, "no open room %s for a notice\n",
			                  peer);
			return;
		}
		purple_conv_chat_write(PURPLE_CONV_CHAT(chat->conv), "", markup,
		                       flags, ts);
		return;
	}

	bare = x2_jid_bare(peer);
	if (bare == NULL || !purple_privacy_check(account, bare)) {
		purple_debug_info(DBG, "notice for a blocked or unusable peer "
		                  "dropped\n");
		g_free(bare);
		return;
	}
	conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, peer,
	                                             account);
	if (conv == NULL && strchr(peer, '/') == NULL &&
	    purple_find_buddy(account, bare) != NULL)
		conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account,
		                               peer);
	g_free(bare);
	if (conv == NULL) {
		/* a stranger, or a room occupant: no window of their making */
		purple_debug_info(DBG, "no conversation for a notice, dropped\n");
		return;
	}
	purple_conversation_write(conv, NULL, markup, flags, ts);
}
