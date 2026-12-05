/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref.c Messages that refer to other messages: inbound and outbound
 *
 * Reactions (XEP-0444), retractions and moderations (XEP-0424/0425) are
 * consumed and shown as a system line; a reply (XEP-0461) loses its fallback
 * quote and gets one clean quote line (ARCHITECTURE 7.11 to 7.14).  The module
 * sits in the inbound chain right before `correction`: a reply is rewritten
 * before the correction marker is put in front of its text (the fallback
 * ranges count from the start of the original body), and the references the
 * module consumes are not recorded as originals.
 *
 * Who wrote what comes from the log of the correction module (corrlog,
 * shared): author identity for the sender checks, display name and an excerpt
 * of the text for quoting.  Authority is checked the way corrections are:
 * bare JID in 1:1, occupant-id (only from a room that advertises
 * urn:xmpp:occupant-id:0) or full JID in a room.
 */
#include <string.h>

#include "xmpp2_internal.h"

#include "debug.h"

#include "core/fallback.h"
#include "core/replace_parse.h"
#include "core/sid.h"
#include "ext/correct.h"
#include "ext/mam.h"
#include "ext/msgref.h"
#include "jutil.h"
#include "namespaces.h"

#define DBG "xmpp2-msgref"

/* Reactions remembered (sender x message), and excerpts kept per log */
#define REACTLOG_SIZE 2048
#define TEXT_CP 120
#define RETRACTED_SIZE 1024
/* Longest reason of a moderator that is shown, in code points */
#define REASON_CP 120
/* Conversations tracked at most in the small per-peer tables */
#define PEERS_MAX 256

X2MsgrefState *
x2_msgref_state(JabberStream *js)
{
	return js ? x2_ext_get_priv(js, &x2_ext_msgref) : NULL;
}

const char *
x2_msgref_last_received(JabberStream *js, const char *peer)
{
	X2MsgrefState *st = x2_msgref_state(js);

	return st && peer ? g_hash_table_lookup(st->last_recv, peer) : NULL;
}

const char *
x2_msgref_last_own(JabberStream *js, const char *peer)
{
	X2MsgrefState *st = x2_msgref_state(js);

	return st && peer ? g_hash_table_lookup(st->own_ref, peer) : NULL;
}

void
x2_msgref_forget_own(JabberStream *js, const char *peer)
{
	X2MsgrefState *st = x2_msgref_state(js);

	if (st != NULL && peer != NULL)
		g_hash_table_remove(st->own_ref, peer);
}

static GHashTable *
peer_table_new(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

static void
remember(GHashTable *t, const char *peer, const char *id)
{
	/* one short string per conversation, but do not grow without bound */
	if (g_hash_table_size(t) >= PEERS_MAX &&
	    !g_hash_table_contains(t, peer))
		g_hash_table_remove_all(t);
	g_hash_table_replace(t, g_strdup(peer), g_strdup(id));
}

static void
msgref_stream_new(JabberStream *js)
{
	X2MsgrefState *st = g_new0(X2MsgrefState, 1);

	st->reactions = x2_reactlog_new(REACTLOG_SIZE);
	st->last_recv = peer_table_new();
	st->own_ref = peer_table_new();
	st->own_pending = peer_table_new();
	st->retracted = x2_dedup_new(RETRACTED_SIZE);
	x2_ext_set_priv(js, &x2_ext_msgref, st);
}

static void
msgref_stream_free(JabberStream *js)
{
	X2MsgrefState *st = x2_msgref_state(js);

	if (st == NULL)
		return;
	x2_reactlog_free(st->reactions);
	g_hash_table_destroy(st->last_recv);
	g_hash_table_destroy(st->own_ref);
	g_hash_table_destroy(st->own_pending);
	x2_dedup_free(st->retracted);
	g_free(st);
	x2_ext_set_priv(js, &x2_ext_msgref, NULL);
}

static void
msgref_plugin_init(PurplePlugin *plugin)
{
	jabber_add_feature(X2_NS_REACTIONS, NULL);
	jabber_add_feature(X2_NS_RETRACT, NULL);
	jabber_add_feature(X2_NS_FALLBACK, NULL);
	x2_msgref_cmd_register();
}

static void
msgref_plugin_uninit(PurplePlugin *plugin)
{
	x2_msgref_cmd_unregister();
	jabber_remove_feature(X2_NS_FALLBACK);
	jabber_remove_feature(X2_NS_RETRACT);
	jabber_remove_feature(X2_NS_REACTIONS);
}

/* ---- bookkeeping of the messages that can be referred to ---- */

/* Is this room message our own, echoed by the room? */
static gboolean
own_room_message(JabberStream *js, const char *from)
{
	JabberID *id = jabber_id_new(from);
	JabberChat *chat = NULL;
	gboolean own;

	if (id != NULL)
		chat = jabber_chat_find(js, id->node, id->domain);
	own = chat != NULL && id->resource != NULL &&
	      purple_strequal(chat->handle, id->resource);
	jabber_id_free(id);
	return own;
}

/*
 * Remembers who wrote a message with a body and the start of its text under
 * every id it can be referred to by, and notes which message /react and
 * /retract would take.  Corrections are not originals: they change neither.
 */
static void
note_message(JabberStream *js, X2MsgrefState *st, X2CorrLog *log,
             const X2Msg *m, const char *from, gboolean groupchat)
{
	xmlnode *body = xmlnode_get_child(m->msg, "body");
	char *text = body ? xmlnode_get_data(body) : NULL;
	char *origin, *who, *excerpt;
	const char *id = xmlnode_get_attrib(m->msg, "id");
	const char *ref;
	gboolean own;

	if (text == NULL || *text == '\0' ||
	    xmlnode_get_child_with_namespace(m->msg, "replace", X2_NS_REPLACE)) {
		g_free(text);
		return;
	}

	origin = x2_sid_origin_id(m->msg);
	who = x2_msgref_display_name(js, m, from);
	excerpt = x2_msgref_snippet(text, TEXT_CP);
	if (id != NULL && *id != '\0')
		x2_corrlog_set_info(log, m->peer, id, who, excerpt);
	if (origin != NULL)
		x2_corrlog_set_info(log, m->peer, origin, who, excerpt);
	if (m->stanza_id != NULL)
		x2_corrlog_set_info(log, m->peer, m->stanza_id, who, excerpt);

	own = groupchat ? own_room_message(js, from) : m->dir == X2_DIR_OUT;
	ref = groupchat ? m->stanza_id : (origin ? origin : id);
	if (ref != NULL && *ref != '\0') {
		if (!own) {
			remember(st->last_recv, m->peer, ref);
		} else if (!groupchat) {
			remember(st->own_ref, m->peer, ref);
		} else {
			const char *pending = g_hash_table_lookup(st->own_pending,
			                                          m->peer);

			/* the room echoes our message: now its stanza-id is known */
			if (pending != NULL && purple_strequal(pending, origin)) {
				remember(st->own_ref, m->peer, m->stanza_id);
				g_hash_table_remove(st->own_pending, m->peer);
			}
		}
	}
	g_free(excerpt);
	g_free(who);
	g_free(origin);
	g_free(text);
}

/* ---- reactions ---- */

static void
show_reactions(JabberStream *js, X2MsgrefState *st, X2CorrLog *log,
               const X2Msg *m, const char *from, const char *sender,
               const X2Reactions *r)
{
	gboolean groupchat = purple_strequal(
		xmlnode_get_attrib(m->msg, "type"), "groupchat");
	X2CorrInfo info = { NULL, NULL };
	char *set = x2_reactions_canonical(r);
	char *who, *quote = NULL, *emojis, *text;
	GString *joined = g_string_new(NULL);
	X2ReactVerdict v;
	guint i;

	v = x2_reactlog_update(st->reactions, m->peer, r->id, sender,
	                       (gint64)m->ts, set);
	g_free(set);
	if (v != X2_REACT_NEW) {
		purple_debug_info(DBG, "reactions to %s from %s: %s\n", r->id,
		                  sender, v == X2_REACT_SAME ? "unchanged"
		                  : "older than the current set, ignored");
		g_string_free(joined, TRUE);
		return;
	}

	if (x2_corrlog_info(log, m->peer, r->id, &info) && info.text != NULL)
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	for (i = 0; i < r->emojis->len; i++)
		g_string_append(joined, g_ptr_array_index(r->emojis, i));
	emojis = g_string_free(joined, FALSE);
	who = x2_msgref_display_name(js, m, from);
	text = x2_msgref_text_reaction(who, m->dir == X2_DIR_OUT && !groupchat,
	                               emojis, quote);
	x2_msgref_notice(js, m->peer, groupchat, m->ts, m->delayed, text);
	g_free(text);
	g_free(who);
	g_free(emojis);
	g_free(quote);
}

/* ---- retraction and moderation ---- */

gboolean
x2_msgref_retraction_is_new(JabberStream *js, const char *peer, const char *id)
{
	X2MsgrefState *st = x2_msgref_state(js);
	char *key;
	gboolean is_new;

	g_return_val_if_fail(st != NULL && peer != NULL && id != NULL, FALSE);

	key = g_strconcat(peer, "\n", id, NULL);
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
		name = g_strdup(id->resource);
	g_free(room);
	jabber_id_free(id);
	return name;
}

/*
 * A moderation is the room's own act: it counts only from the bare room JID
 * of this conversation.  Any occupant can send a <retract/> that looks like
 * one, from room/nick.
 */
static void
show_moderation(JabberStream *js, X2CorrLog *log, const X2Msg *m,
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
	if (!x2_msgref_retraction_is_new(js, m->peer, t->id))
		return;
	if (x2_corrlog_info(log, m->peer, t->id, &info) && info.text != NULL)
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
static void
show_retraction(JabberStream *js, X2CorrLog *log, const X2Msg *m,
                const char *from, const char *sender, gboolean groupchat,
                const X2Retract *t)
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
	v = x2_corrlog_check(log, m->peer, t->id, sender);
	if (v == X2_CORR_MISMATCH) {
		purple_debug_warning(DBG, "retraction of %s by %s in %s dropped: "
		                     "other author (forged)\n", t->id, sender,
		                     m->peer);
		return;
	}
	/* an original we never saw cannot be checked: say who retracted,
	 * not what */
	if (!x2_msgref_retraction_is_new(js, m->peer, t->id))
		return;
	if (v == X2_CORR_OK && x2_corrlog_info(log, m->peer, t->id, &info) &&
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

/* ---- replies ---- */

/*
 * Removes the fallback quote of a reply from the body and finds what the
 * reply refers to: the logged message of this conversation (author and
 * text), else the text of the fallback.  Returns the line to put before the
 * reply, or NULL when there is nothing to quote.
 */
static char *
reply_marker(X2CorrLog *log, const X2Msg *m, const X2Reply *r)
{
	X2CorrInfo info = { NULL, NULL };
	char *removed = NULL, *source = NULL, *quote, *marker;
	const char *who = NULL;

	x2_fallback_strip(m->msg, X2_NS_REPLY, &removed);
	if (x2_corrlog_info(log, m->peer, r->id, &info) && info.text != NULL) {
		who = info.who;
		quote = x2_msgref_snippet(info.text, X2_MSGREF_QUOTE_CP);
	} else if (removed != NULL) {
		/* the sender's own words; we cannot tell whose they quote */
		source = x2_reply_unquote(removed);
		quote = source ? x2_msgref_snippet(source, X2_MSGREF_QUOTE_CP)
		               : NULL;
	} else {
		quote = NULL;
	}
	marker = quote ? x2_msgref_reply_marker(who, quote) : NULL;
	g_free(quote);
	g_free(source);
	g_free(removed);
	return marker;
}

/* Puts @a marker before the text of the body (its text may be empty now) */
static void
prepend_to_body(xmlnode *message, const char *marker)
{
	xmlnode *body = xmlnode_get_child(message, "body");
	char *text = body ? xmlnode_get_data(body) : NULL;
	char *both = g_strconcat(marker, text ? text : "", NULL);

	x2_fallback_set_body(message, both);
	g_free(both);
	g_free(text);
}

/* ---- the hooks ---- */

static X2Verdict
msgref_inbound(JabberStream *js, X2Msg *m)
{
	X2MsgrefState *st = x2_msgref_state(js);
	X2CorrectState *cs = x2_correct_state(js);
	const char *type = xmlnode_get_attrib(m->msg, "type");
	const char *from = xmlnode_get_attrib(m->msg, "from");
	gboolean groupchat = purple_strequal(type, "groupchat");
	X2Reactions reactions;
	X2Retract retract;
	X2Reply reply;
	char *marker = NULL;
	X2Verdict verdict = X2_PASS;
	char *sender;

	if (st == NULL || cs == NULL || m->peer == NULL ||
	    purple_strequal(type, "error"))
		return X2_PASS;

	/* an occupant-id counts only from a room that stamps and strips them */
	sender = x2_replace_sender(m->msg, from, groupchat, groupchat &&
	                           x2_mam_room_has_occupant_id(js, m->archive));
	if (sender == NULL)
		return X2_PASS;

	if (x2_reactions_parse(m->msg, &reactions)) {
		/* a reaction needs a sender we can name: a nick in a room */
		if (!groupchat || strchr(from, '/') != NULL)
			show_reactions(js, st, cs->log, m, from, sender,
			               &reactions);
		x2_reactions_clear(&reactions);
		verdict = X2_CONSUMED;
	} else if (x2_retract_parse(m->msg, &retract)) {
		/* the body of a retraction is its fallback (XEP-0424): never shown */
		if (retract.moderated)
			show_moderation(js, cs->log, m, from, &retract);
		else
			show_retraction(js, cs->log, m, from, sender, groupchat,
			                &retract);
		x2_retract_clear(&retract);
		verdict = X2_CONSUMED;
	} else {
		if (x2_reply_parse(m->msg, &reply)) {
			marker = reply_marker(cs->log, m, &reply);
			x2_reply_clear(&reply);
		}
		/* the log keeps the text of the reply without the quote */
		note_message(js, st, cs->log, m, from, groupchat);
		if (marker != NULL)
			prepend_to_body(m->msg, marker);
		g_free(marker);
	}
	g_free(sender);
	return verdict;
}

/* What /retract and the echo of a room need to know about our own sends */
static void
msgref_outbound(JabberStream *js, xmlnode *message, X2Out *o)
{
	X2MsgrefState *st = x2_msgref_state(js);
	X2CorrectState *cs = x2_correct_state(js);
	xmlnode *body = xmlnode_get_child(message, "body");
	char *peer, *text, *excerpt;

	if (st == NULL || cs == NULL || !o->has_body || o->id == NULL ||
	    cs->pending != NULL || body == NULL)
		return;

	peer = x2_msg_peer_of(js, xmlnode_get_attrib(message, "to"),
	                      xmlnode_get_attrib(message, "type"), message);
	if (peer == NULL)
		return;
	if (o->groupchat) {
		/* the echo of the room brings the stanza-id */
		remember(st->own_pending, peer, o->id);
	} else {
		char *who = g_strdup(_("You"));

		text = xmlnode_get_data(body);
		excerpt = text ? x2_msgref_snippet(text, TEXT_CP) : NULL;
		remember(st->own_ref, peer, o->id);
		x2_corrlog_set_info(cs->log, peer, o->id, who, excerpt);
		g_free(excerpt);
		g_free(text);
		g_free(who);
	}
	g_free(peer);
}

const X2Ext x2_ext_msgref = {
	.name = "msgref",
	.plugin_init = msgref_plugin_init,
	.plugin_uninit = msgref_plugin_uninit,
	.stream_new = msgref_stream_new,
	.stream_free = msgref_stream_free,
	.inbound = msgref_inbound,
	.outbound = msgref_outbound,
};
