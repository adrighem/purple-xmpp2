/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_cmd.c The /react command (XEP-0444, outgoing)
 *
 * "/react EMOJI..." sets our reactions to the newest message that came in
 * the conversation; no emoji takes them back.  The message is addressed by
 * the id the other side knows: the origin-id or id in 1:1, the stanza-id
 * stamped by the room in a group chat (XEP-0444).  In a room the echo of our
 * own reaction brings the line; in 1:1 it is written when sent.
 */
#include <string.h>

#include "xmpp2_internal.h"

#include "cmds.h"
#include "conversation.h"
#include "debug.h"
#include "util.h"

#include "core/jid.h"
#include "core/sid.h"
#include "ext/correct.h"
#include "ext/mam.h"
#include "ext/msgref.h"

#define DBG "xmpp2-msgref"

static PurpleCmdId react_id;
static PurpleCmdId retract_id;

static PurpleCmdRet
fail(char **error, const char *msg)
{
	*error = g_strdup(msg);
	return PURPLE_CMD_RET_FAILED;
}

/* The words of "A B,C" as a NULL-terminated vector, empty words dropped */
static char **
split_emojis(const char *args)
{
	char **words = g_strsplit_set(args ? args : "", " \t,", -1);
	GPtrArray *kept = g_ptr_array_new();
	guint i;

	for (i = 0; words[i] != NULL; i++) {
		if (*words[i] != '\0')
			g_ptr_array_add(kept, g_strdup(words[i]));
	}
	g_strfreev(words);
	g_ptr_array_add(kept, NULL);
	return (char **)g_ptr_array_free(kept, FALSE);
}

/*
 * Gives @a msg its id and origin-id, sends it, and keeps a 1:1 copy out of a
 * catch-up.  Not x2_msg_prepare_outgoing(): the outbound hooks are for
 * messages the user wrote.  They would make a retraction (it has a fallback
 * body) the message /correct or /retract take next, ask for a receipt, and
 * raise the tick signal.
 */
static void
send_message(JabberStream *js, xmlnode *msg, const char *peer,
             gboolean groupchat)
{
	char *id = x2_sid_new_id();

	xmlnode_set_attrib(msg, "id", id);
	x2_sid_add_origin_id(msg, id);
	if (!groupchat)
		x2_mam_note_sent(js, peer, id);
	g_free(id);
	jabber_send(js, msg);
}

/* The reaction line for what we just sent in 1:1 (a room echoes it) */
static void
show_own_reactions(JabberStream *js, const char *peer, const char *target,
                   const char *const *emojis)
{
	X2MsgrefState *st = x2_msgref_state(js);
	X2CorrInfo info = { NULL, NULL };
	X2CorrectState *cs = x2_correct_state(js);
	X2Reactions r = { NULL, g_ptr_array_new_with_free_func(g_free) };
	char *me = jabber_id_get_bare_jid(js->user), *set, *joined, *quote = NULL;
	char *text;
	guint i;

	for (i = 0; emojis[i] != NULL; i++)
		g_ptr_array_add(r.emojis, g_strdup(emojis[i]));
	set = x2_reactions_canonical(&r);
	/* so that the same set from another device of ours stays silent */
	x2_reactlog_update(st->reactions, peer, target, me, time(NULL), set);
	if (cs != NULL &&
	    x2_corrlog_info_ref(cs->log, peer, FALSE, target, &info) &&
	    info.text != NULL)
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	joined = g_strjoinv("", (char **)emojis);
	text = x2_msgref_text_reaction(NULL, TRUE, joined, quote);
	x2_msgref_notice(js, peer, FALSE, time(NULL), FALSE, text);
	g_free(text);
	g_free(joined);
	g_free(quote);
	g_free(set);
	g_free(me);
	g_ptr_array_free(r.emojis, TRUE);
}

static PurpleCmdRet
cmd_react(PurpleConversation *conv, const gchar *cmd, gchar **args,
          gchar **error, void *data)
{
	PurpleConnection *gc = purple_conversation_get_gc(conv);
	JabberStream *js = gc ? purple_connection_get_protocol_data(gc) : NULL;
	gboolean chat = purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_CHAT;
	const char *name = purple_conversation_get_name(conv);
	const char *target;
	char **emojis;
	char *peer;
	xmlnode *msg;

	if (x2_msgref_state(js) == NULL)
		return fail(error, _("Not connected."));

	peer = x2_msg_peer_of(js, name, chat ? "groupchat" : "chat", NULL);
	target = x2_msgref_last_received(js, peer);
	if (target == NULL) {
		g_free(peer);
		return fail(error, chat
		            ? _("No message to react to yet: a room message needs "
		                "an id stamped by the room.")
		            : _("There is no message from the other side in this "
		                "conversation to react to."));
	}

	emojis = split_emojis(args[0]);
	msg = x2_reactions_new_message(name, chat, target,
	                               (const char *const *)emojis);
	if (msg == NULL) {
		g_strfreev(emojis);
		g_free(peer);
		return fail(error, _("Usage: /react EMOJI ...  (separate several "
		                     "emoji with spaces; at most 16; /react alone "
		                     "takes your reactions back)"));
	}

	send_message(js, msg, peer, chat);
	if (!chat)
		show_own_reactions(js, peer, target, (const char *const *)emojis);
	purple_debug_info(DBG, "sent %u reaction(s) to %s in %s\n",
	                  g_strv_length(emojis), target, peer);
	xmlnode_free(msg);
	g_strfreev(emojis);
	g_free(peer);
	return PURPLE_CMD_RET_OK;
}

/* The line for our own retraction in 1:1 (a room echoes it) */
static void
show_own_retraction(JabberStream *js, const char *peer, const char *id)
{
	X2CorrectState *cs = x2_correct_state(js);
	X2CorrInfo info = { NULL, NULL };
	char *quote = NULL, *text, *me = jabber_id_get_bare_jid(js->user);

	/* so that a copy from the archive stays silent (it is by our bare JID,
	 * see x2_correct_sender()) */
	if (!x2_msgref_retraction_is_new(js, peer, id, me)) {
		g_free(me);
		return;
	}
	g_free(me);
	if (cs != NULL && x2_corrlog_info_ref(cs->log, peer, FALSE, id, &info) &&
	    info.text != NULL)
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	text = x2_msgref_text_retract(NULL, TRUE, quote);
	x2_msgref_notice(js, peer, FALSE, time(NULL), FALSE, text);
	g_free(text);
	g_free(quote);
}

static PurpleCmdRet
cmd_retract(PurpleConversation *conv, const gchar *cmd, gchar **args,
            gchar **error, void *data)
{
	PurpleConnection *gc = purple_conversation_get_gc(conv);
	JabberStream *js = gc ? purple_connection_get_protocol_data(gc) : NULL;
	gboolean chat = purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_CHAT;
	const char *name = purple_conversation_get_name(conv);
	char *peer, *id;
	xmlnode *msg;

	if (x2_msgref_state(js) == NULL)
		return fail(error, _("Not connected."));

	peer = x2_msg_peer_of(js, name, chat ? "groupchat" : "chat", NULL);
	id = g_strdup(x2_msgref_last_own(js, peer));
	if (id == NULL) {
		g_free(peer);
		return fail(error, chat
		            ? _("There is no message of yours in this room to "
		                "retract (it must have been sent in this session "
		                "and echoed by the room with an id).")
		            : _("There is no message of yours in this conversation "
		                "to retract (it must have been sent in this "
		                "session)."));
	}

	msg = x2_retract_new_message(name, chat, id);
	send_message(js, msg, peer, chat);
	if (!chat)
		show_own_retraction(js, peer, id);
	x2_msgref_forget_own(js, peer);
	purple_debug_info(DBG, "sent retraction of %s in %s\n", id, peer);
	xmlnode_free(msg);
	g_free(id);
	g_free(peer);
	return PURPLE_CMD_RET_OK;
}

void
x2_msgref_cmd_register(void)
{
	retract_id = purple_cmd_register("retract", "", PURPLE_CMD_P_PRPL,
	                                 PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_CHAT |
	                                 PURPLE_CMD_FLAG_PRPL_ONLY |
	                                 PURPLE_CMD_FLAG_ALLOW_WRONG_ARGS,
	                                 XMPP2_PRPL_ID, cmd_retract,
	                                 _("retract:  Retract your last message "
	                                   "in this conversation (XEP-0424)"),
	                                 NULL);
	react_id = purple_cmd_register("react", "s", PURPLE_CMD_P_PRPL,
	                               PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_CHAT |
	                               PURPLE_CMD_FLAG_PRPL_ONLY |
	                               PURPLE_CMD_FLAG_ALLOW_WRONG_ARGS,
	                               XMPP2_PRPL_ID, cmd_react,
	                               _("react [EMOJI ...]:  React to the last "
	                                 "message received in this conversation "
	                                 "(XEP-0444); no emoji takes your "
	                                 "reactions back"), NULL);
}

void
x2_msgref_cmd_unregister(void)
{
	if (retract_id != 0)
		purple_cmd_unregister(retract_id);
	retract_id = 0;
	if (react_id != 0)
		purple_cmd_unregister(react_id);
	react_id = 0;
}
