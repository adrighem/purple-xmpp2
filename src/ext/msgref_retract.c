/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_retract.c Retractions and moderations: who may take a message
 * back, and the notice that says so (XEP-0424, XEP-0425, ARCHITECTURE 7.14)
 */
#include <string.h>

#include "xmpp2_internal.h"

#include "debug.h"

#include "ext/correct.h"
#include "ext/msgref.h"
#include "jutil.h"

#define DBG "xmpp2-msgref"

/* Longest reason of a moderator that is shown, in code points */
#define REASON_CP 120

gboolean
x2_msgref_retraction_is_new(JabberStream *js, const char *peer, const char *id,
                            const char *sender)
{
	X2MsgrefState *st = x2_msgref_state(js);
	char *key;
	gboolean is_new;

	g_return_val_if_fail(st != NULL && peer != NULL && id != NULL, FALSE);

	key = g_strconcat(peer, "\n", id, "\n", sender ? sender : "", NULL);
	is_new = x2_dedup_add(st->retracted, key);
	g_free(key);
	return is_new;
}

/* The nick of a moderator named by the room ("room/nick"), else NULL */
static char *
moderator_name(const X2Msg *m, const char *by)
{
	JabberID *id = by ? jabber_id_new(by) : NULL;
	char *room = id ? jabber_id_get_bare_jid(id) : NULL;
	char *name = NULL;

	if (id != NULL && id->resource != NULL &&
	    purple_strequal(room, m->archive))
		name = x2_msgref_clean_name(id->resource);
	g_free(room);
	jabber_id_free(id);
	return name;
}

/*
 * A moderation is the room's own act: it counts only from the bare room JID
 * of this conversation.  Any occupant can send a <retract/> that looks like
 * one, from room/nick.
 */
void
x2_msgref_show_moderation(JabberStream *js, X2CorrLog *log, const X2Msg *m,
                           const char *from, const X2Retract *t)
{
	X2CorrInfo info = { NULL, NULL };
	char *quote = NULL, *mod, *reason = NULL, *text;

	if (!purple_strequal(from, m->archive) || !purple_strequal(
	        xmlnode_get_attrib(m->msg, "type"), "groupchat")) {
		purple_debug_warning(DBG, "moderation of %s from %s dropped: "
		                     "not from the room itself (forged)\n", t->id,
		                     from);
		return;
	}
	if (!x2_msgref_retraction_is_new(js, m->peer, t->id, NULL))
		return;
	if (x2_corrlog_info_ref(log, m->peer, TRUE, t->id, &info) &&
	    info.text != NULL)
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	if (t->reason != NULL)
		reason = x2_msgref_snippet(t->reason, REASON_CP);
	mod = moderator_name(m, t->by);
	text = x2_msgref_text_moderated(info.who, mod, reason, quote);
	x2_msgref_notice(js, m->peer, TRUE, m->ts, m->delayed, text);
	g_free(text);
	g_free(mod);
	g_free(reason);
	g_free(quote);
}

/* The author takes a message back: only if the original was theirs */
void
x2_msgref_show_retraction(JabberStream *js, X2CorrLog *log, const X2Msg *m,
                           const char *from, const char *sender,
                           gboolean groupchat, const X2Retract *t)
{
	X2CorrInfo info = { NULL, NULL };
	X2CorrVerdict v;
	char *quote = NULL, *who, *text;

	/* in a room the retraction comes from a nick, not from the room */
	if (groupchat && strchr(from, '/') == NULL) {
		purple_debug_warning(DBG, "retraction of %s from the room "
		                     "itself dropped: not a moderation\n", t->id);
		return;
	}
	v = x2_corrlog_check_ref(log, m->peer, groupchat, t->id, sender);
	if (v == X2_CORR_MISMATCH) {
		purple_debug_warning(DBG, "retraction of %s by %s in %s dropped: "
		                     "other author (forged)\n", t->id, sender,
		                     m->peer);
		return;
	}
	/* an original we never saw cannot be checked: say who retracted,
	 * not what.  Reported once per sender: a forged retraction of an
	 * unknown id must not hide the author's own one later. */
	if (!x2_msgref_retraction_is_new(js, m->peer, t->id, sender))
		return;
	if (v == X2_CORR_OK &&
	    x2_corrlog_info_ref(log, m->peer, groupchat, t->id, &info) &&
	    info.text != NULL)
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	who = x2_msgref_display_name(js, m, from);
	text = x2_msgref_text_retract(who, m->dir == X2_DIR_OUT && !groupchat,
	                              quote);
	x2_msgref_notice(js, m->peer, groupchat, m->ts, m->delayed, text);
	g_free(text);
	g_free(who);
	g_free(quote);
}
