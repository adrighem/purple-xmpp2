/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file spam.c XEP-0377 spam reporting with XEP-0191 blocking
 *
 * "Report Spam and Block" in the buddy context menu and "/spam" in a 1:1
 * conversation ask for confirmation, then send one blocking command whose
 * item carries a spam report (and the stanza-id of the contact's last
 * message, if we know a trusted one).  The JID is put on the libpurple
 * deny list too, so Pidgin's privacy dialog agrees.  A server that does not
 * advertise urn:xmpp:reporting:1 gets a plain block.  Observer only: the
 * inbound hook remembers the newest stanza-id per contact and never consumes.
 */
#include "xmpp2_internal.h"

#include "cmds.h"
#include "conversation.h"
#include "debug.h"
#include "notify.h"
#include "privacy.h"
#include "request.h"
#include "util.h"

#include "core/spam_proto.h"
#include "ext/ext.h"
#include "jutil.h"

#define LOG "xmpp2-spam"

/* Contacts tracked at most; the least recently updated one is dropped */
#define LAST_CAPACITY 256

extern const X2Ext x2_ext_spam;

typedef struct {
	guint64 seq;     /* update order, for eviction */
	char *archive;   /* who stamped sid */
	char *sid;       /* newest trusted stanza-id from the contact */
	time_t ts;
} LastMsg;

typedef struct {
	GHashTable *last;  /* bare JID -> LastMsg, at most LAST_CAPACITY */
	guint64 seq;
	gboolean reporting; /* our server advertises urn:xmpp:reporting:1 */
} SpamPriv;

typedef struct {
	PurpleConnection *gc;
	char *jid;       /* bare JID to report */
} Request;

static PurpleCmdId cmd_id;

static void
last_msg_free(gpointer data)
{
	LastMsg *l = data;

	g_free(l->archive);
	g_free(l->sid);
	g_free(l);
}

static SpamPriv *
get_priv(JabberStream *js)
{
	return js->x2 ? x2_ext_get_priv(js, &x2_ext_spam) : NULL;
}

static void
spam_stream_new(JabberStream *js)
{
	SpamPriv *priv = g_new0(SpamPriv, 1);

	priv->last = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                   last_msg_free);
	x2_ext_set_priv(js, &x2_ext_spam, priv);
}

static void
spam_stream_free(JabberStream *js)
{
	SpamPriv *priv = get_priv(js);

	if (priv == NULL)
		return;
	g_hash_table_destroy(priv->last);
	g_free(priv);
	x2_ext_set_priv(js, &x2_ext_spam, NULL);
}

/* Only our own server domain: the reporting feature is the server's */
static void
spam_server_info(JabberStream *js, const char *from, xmlnode *query)
{
	SpamPriv *priv = get_priv(js);
	xmlnode *f;

	if (priv == NULL || !purple_strequal(from, js->user->domain))
		return;
	for (f = xmlnode_get_child(query, "feature"); f;
	     f = xmlnode_get_next_twin(f)) {
		if (purple_strequal(xmlnode_get_attrib(f, "var"),
		                    X2_NS_REPORTING)) {
			priv->reporting = TRUE;
			purple_debug_info(LOG, "server accepts spam reports\n");
			return;
		}
	}
}

/* Drops the least recently updated contact. */
static void
evict_oldest(GHashTable *last)
{
	GHashTableIter it;
	gpointer key, value;
	gpointer oldest = NULL;
	guint64 seq = G_MAXUINT64;

	g_hash_table_iter_init(&it, last);
	while (g_hash_table_iter_next(&it, &key, &value)) {
		if (((LastMsg *)value)->seq <= seq) {
			seq = ((LastMsg *)value)->seq;
			oldest = key;
		}
	}
	if (oldest != NULL)
		g_hash_table_remove(last, oldest);
}

/* The newest message with a trusted stanza-id of each 1:1 contact. */
static X2Verdict
spam_inbound(JabberStream *js, X2Msg *m)
{
	SpamPriv *priv = get_priv(js);
	LastMsg *l;

	if (priv == NULL || m->dir != X2_DIR_IN || m->peer == NULL ||
	    m->stanza_id == NULL || m->archive == NULL ||
	    strchr(m->peer, '/') != NULL ||
	    xmlnode_get_child(m->msg, "body") == NULL)
		return X2_PASS;

	l = g_hash_table_lookup(priv->last, m->peer);
	if (l == NULL) {
		if (g_hash_table_size(priv->last) >= LAST_CAPACITY)
			evict_oldest(priv->last);
		l = g_new0(LastMsg, 1);
		g_hash_table_insert(priv->last, g_strdup(m->peer), l);
	}
	l->seq = ++priv->seq;
	/* catch-up delivers old messages after newer live ones */
	if (l->sid != NULL && m->ts < l->ts)
		return X2_PASS;
	g_free(l->sid);
	g_free(l->archive);
	l->sid = g_strdup(m->stanza_id);
	l->archive = g_strdup(m->archive);
	l->ts = m->ts;
	return X2_PASS;
}

static void
notice(PurpleAccount *account, const char *jid, const char *text)
{
	PurpleConversation *conv = purple_find_conversation_with_account(
		PURPLE_CONV_TYPE_IM, jid, account);
	char *esc;

	if (conv == NULL)
		return;
	esc = purple_markup_escape_text(text, -1);
	purple_conversation_write(conv, NULL, esc,
	                          PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG,
	                          time(NULL));
	g_free(esc);
}

static void
block_result_cb(JabberStream *js, const char *from, JabberIqType type,
                const char *id, xmlnode *packet, gpointer data)
{
	if (type != JABBER_IQ_ERROR)
		return;
	purple_notify_error(js->gc, _("Report spam and block"),
	                    _("The server refused to block the contact."), NULL);
	/* we added the contact to the deny list before asking: resync */
	jabber_request_block_list(js);
}

/* Sends the blocking command and mirrors it in the privacy list. */
static void
send_block(JabberStream *js, const char *jid)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	SpamPriv *priv = get_priv(js);
	LastMsg *l = priv ? g_hash_table_lookup(priv->last, jid) : NULL;
	gboolean report = priv != NULL && priv->reporting;
	xmlnode *block;
	JabberIq *iq;

	block = x2_spam_block_new(jid, report, l ? l->archive : NULL,
	                          l ? l->sid : NULL);
	if (block == NULL)
		return;
	iq = jabber_iq_new(js, JABBER_IQ_SET);
	xmlnode_insert_child(iq->node, block);
	jabber_iq_set_callback(iq, block_result_cb, NULL);
	jabber_iq_send(iq);
	purple_debug_info(LOG, "blocked %s, report=%d stanza-id=%s\n", jid,
	                  report, (report && l && l->sid) ? l->sid : "(none)");

	purple_privacy_deny_add(account, jid, TRUE);
	notice(account, jid, report ? _("Reported as spam and blocked.") :
	                              _("Blocked."));
}

static void
confirmed_cb(void *data, int action)
{
	Request *req = data;
	JabberStream *js = purple_connection_get_protocol_data(req->gc);

	if (js != NULL)
		send_block(js, req->jid);
	g_free(req->jid);
	g_free(req);
}

static void
canceled_cb(void *data, int action)
{
	Request *req = data;

	g_free(req->jid);
	g_free(req);
}

/*
 * May the bare JID @a bare be reported and blocked?  Not our own account,
 * not a joined room and not the service of one: /spam in the conversation of
 * a private message to a room occupant (room@service/nick) would otherwise
 * block the whole room (core/spam_proto.h).
 */
static gboolean
spam_target_ok(JabberStream *js, const char *bare)
{
	GPtrArray *refused = g_ptr_array_new_with_free_func(g_free);
	GHashTableIter it;
	gpointer value;
	char *own = jabber_id_get_bare_jid(js->user);
	gboolean ok;

	g_hash_table_iter_init(&it, js->chats);
	while (g_hash_table_iter_next(&it, NULL, &value)) {
		const JabberChat *chat = value;

		g_ptr_array_add(refused, g_strdup_printf("%s@%s", chat->room,
		                                         chat->server));
		g_ptr_array_add(refused, g_strdup(chat->server));
	}
	g_ptr_array_add(refused, NULL);
	ok = x2_spam_target_ok(bare, own, (const char *const *)refused->pdata);
	g_ptr_array_free(refused, TRUE);
	g_free(own);
	return ok;
}

/** Ask, then block (and report, if the server takes reports) @a name. */
static gboolean
spam_ask(JabberStream *js, const char *name)
{
	SpamPriv *priv = get_priv(js);
	PurpleAccount *account = purple_connection_get_account(js->gc);
	gboolean report = priv != NULL && priv->reporting;
	char *bare = jabber_get_bare_jid(name);
	char *primary;
	Request *req;

	if (bare == NULL || *bare == '\0' || !spam_target_ok(js, bare)) {
		g_free(bare);
		return FALSE;
	}
	if (!(js->server_caps & JABBER_CAP_BLOCKING)) {
		purple_notify_error(js->gc, _("Report spam and block"),
		                    _("Server doesn't support blocking"), NULL);
		g_free(bare);
		return FALSE;
	}

	req = g_new0(Request, 1);
	req->gc = js->gc;
	req->jid = bare;
	primary = g_strdup_printf(report ?
		_("Report %s as spam and block them?") : _("Block %s as spam?"),
		bare);
	purple_request_action(js->gc, _("Report spam and block"), primary,
		report ? _("Your server gets a spam report with the block and "
		           "no longer delivers messages from this contact.") :
		         _("Your server no longer delivers messages from this "
		           "contact. It does not support spam reports."),
		0, account, bare, NULL, req, 2,
		report ? _("_Report and block") : _("_Block"),
		G_CALLBACK(confirmed_cb), _("_Cancel"), G_CALLBACK(canceled_cb));
	g_free(primary);
	return TRUE;
}

static void
buddy_spam_action(PurpleBlistNode *node, gpointer data)
{
	PurpleBuddy *buddy = (PurpleBuddy *)node;
	PurpleConnection *gc = purple_account_get_connection(
		purple_buddy_get_account(buddy));
	JabberStream *js = gc ? purple_connection_get_protocol_data(gc) : NULL;

	if (js != NULL)
		spam_ask(js, purple_buddy_get_name(buddy));
}

static void
spam_buddy_menu(JabberStream *js, PurpleBuddy *buddy, GList **menu)
{
	SpamPriv *priv = get_priv(js);
	PurpleMenuAction *act;

	char *bare = jabber_get_bare_jid(purple_buddy_get_name(buddy));
	gboolean ok;

	ok = priv != NULL && (js->server_caps & JABBER_CAP_BLOCKING) &&
	     bare != NULL && spam_target_ok(js, bare);
	g_free(bare);
	if (!ok)
		return;
	act = purple_menu_action_new(priv->reporting ?
		_("Report Spam and Block") : _("Block as Spam"),
		PURPLE_CALLBACK(buddy_spam_action), NULL, NULL);
	*menu = g_list_append(*menu, act);
}

static PurpleCmdRet
cmd_spam(PurpleConversation *conv, const gchar *cmd, gchar **args,
         gchar **error, void *data)
{
	PurpleConnection *gc = purple_conversation_get_gc(conv);
	JabberStream *js = gc ? purple_connection_get_protocol_data(gc) : NULL;

	if (js == NULL || js->x2 == NULL) {
		*error = g_strdup(_("Not connected."));
		return PURPLE_CMD_RET_FAILED;
	}
	if (!spam_ask(js, purple_conversation_get_name(conv))) {
		*error = g_strdup(_("Cannot report this conversation (yourself, a "
		                    "room, or a private message in a room)."));
		return PURPLE_CMD_RET_FAILED;
	}
	return PURPLE_CMD_RET_OK;
}

static void
spam_plugin_init(PurplePlugin *plugin)
{
	cmd_id = purple_cmd_register("spam", "", PURPLE_CMD_P_PRPL,
	                             PURPLE_CMD_FLAG_IM |
	                             PURPLE_CMD_FLAG_PRPL_ONLY,
	                             XMPP2_PRPL_ID, cmd_spam,
	                             _("spam:  Report the contact of this "
	                               "conversation as spam and block them "
	                               "(XEP-0377)"), NULL);
}

static void
spam_plugin_uninit(PurplePlugin *plugin)
{
	if (cmd_id != 0)
		purple_cmd_unregister(cmd_id);
	cmd_id = 0;
}

const X2Ext x2_ext_spam = {
	.name = "spam",
	.plugin_init = spam_plugin_init,
	.plugin_uninit = spam_plugin_uninit,
	.stream_new = spam_stream_new,
	.stream_free = spam_stream_free,
	.server_info = spam_server_info,
	.inbound = spam_inbound,
	.buddy_menu = spam_buddy_menu,
};
