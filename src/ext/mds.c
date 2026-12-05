/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file mds.c XEP-0490 Message Displayed Synchronization, outgoing half
 *
 * Pidgin tells the prpl when the user looks at a conversation but offers no
 * way to clear its unread state from the outside, so only the outgoing
 * direction exists: when a conversation is focused we publish its newest
 * stanza-id to the PEP node urn:xmpp:mds:displayed:0 and other clients (Gajim,
 * Conversations, Dino) mark the chat as read.
 */
#include "xmpp2_internal.h"

#include "account.h"
#include "accountopt.h"
#include "debug.h"

#include "core/mds_proto.h"
#include "ext/mds.h"
#include "chat.h"
#include "jutil.h"

#define LOG "xmpp2-mds"

/* Conversations tracked at most; the least recently updated is dropped */
#define CONVS_CAPACITY 256

typedef struct {
	guint64 seq;           /* update order, for eviction */
	char *archive;         /* who stamped last_sid */
	char *last_sid;        /* newest displayable message */
	time_t last_ts;
	char *published_sid;   /* what we last published */
	gint64 published_at;   /* monotonic microseconds of that publication */
} ConvState;

struct _X2Mds {
	GHashTable *convs;     /* bare JID -> ConvState, at most CONVS_CAPACITY */
	guint64 seq;
	gboolean capable;      /* account disco#info lists publish-options */
	gboolean failed;       /* the server refused a publication */
};

static void
conv_state_free(gpointer data)
{
	ConvState *st = data;

	g_free(st->archive);
	g_free(st->last_sid);
	g_free(st->published_sid);
	g_free(st);
}

X2Mds *
x2_mds_new(void)
{
	X2Mds *mds = g_new0(X2Mds, 1);

	mds->convs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                   conv_state_free);
	return mds;
}

void
x2_mds_free(X2Mds *mds)
{
	if (mds == NULL)
		return;
	g_hash_table_destroy(mds->convs);
	g_free(mds);
}

void
x2_mds_account_options(GList **opts)
{
	*opts = g_list_append(*opts,
		purple_account_option_bool_new(
			_("Sync read state to other devices"), X2_PREF_MDS, TRUE));
}

void
x2_mds_server_info(JabberStream *js, const char *from, xmlnode *query)
{
	X2Mds *mds = x2_markers_mds(js);
	char *bare = jabber_id_get_bare_jid(js->user);
	xmlnode *f;

	if (mds == NULL || !purple_strequal(from, bare)) {
		g_free(bare);
		return;
	}
	g_free(bare);

	for (f = xmlnode_get_child(query, "feature"); f;
	     f = xmlnode_get_next_twin(f)) {
		if (purple_strequal(xmlnode_get_attrib(f, "var"),
		                    X2_NS_PUBSUB_PUBLISH_OPTIONS)) {
			mds->capable = TRUE;
			purple_debug_info(LOG, "account supports PEP "
			                  "publish-options\n");
			return;
		}
	}
}

/* Drops the least recently updated conversation. */
static void
evict_oldest(GHashTable *convs)
{
	GHashTableIter it;
	gpointer key, value;
	gpointer oldest = NULL;
	guint64 seq = G_MAXUINT64;

	g_hash_table_iter_init(&it, convs);
	while (g_hash_table_iter_next(&it, &key, &value)) {
		if (((ConvState *)value)->seq <= seq) {
			seq = ((ConvState *)value)->seq;
			oldest = key;
		}
	}
	if (oldest != NULL)
		g_hash_table_remove(convs, oldest);
}

void
x2_mds_note(JabberStream *js, const X2Msg *m)
{
	X2Mds *mds = x2_markers_mds(js);
	ConvState *st;

	if (mds == NULL || m->peer == NULL || m->stanza_id == NULL ||
	    m->archive == NULL || strchr(m->peer, '/') != NULL ||
	    xmlnode_get_child(m->msg, "body") == NULL)
		return;

	st = g_hash_table_lookup(mds->convs, m->peer);
	if (st == NULL) {
		if (g_hash_table_size(mds->convs) >= CONVS_CAPACITY)
			evict_oldest(mds->convs);
		st = g_new0(ConvState, 1);
		g_hash_table_insert(mds->convs, g_strdup(m->peer), st);
	}
	st->seq = ++mds->seq;
	/* catch-up delivers old messages after newer live ones */
	if (st->last_sid != NULL && m->ts < st->last_ts)
		return;

	g_free(st->last_sid);
	g_free(st->archive);
	st->last_sid = g_strdup(m->stanza_id);
	st->archive = g_strdup(m->archive);
	st->last_ts = m->ts;
}

static void
publish_result_cb(JabberStream *js, const char *from, JabberIqType type,
                  const char *id, xmlnode *packet, gpointer data)
{
	X2Mds *mds = x2_markers_mds(js);

	if (type != JABBER_IQ_ERROR || mds == NULL)
		return;
	/* e.g. precondition-not-met against a node with other settings:
	 * retrying every focus would only repeat the error */
	purple_debug_warning(LOG, "server refused the publication, sync off "
	                     "for this session\n");
	mds->failed = TRUE;
}

/* A conversation named room@service/nick of a room we have joined */
static gboolean
is_room_pm(JabberStream *js, const char *name)
{
	JabberID *id = jabber_id_new(name);
	gboolean pm = id != NULL && id->node != NULL && id->resource != NULL &&
	              jabber_chat_find(js, id->node, id->domain) != NULL;

	jabber_id_free(id);
	return pm;
}

void
x2_mds_focused(JabberStream *js, const char *name)
{
	X2Mds *mds = x2_markers_mds(js);
	PurpleAccount *account = purple_connection_get_account(js->gc);
	ConvState *st;
	xmlnode *pubsub;
	JabberIq *iq;
	gint64 now;
	char *bare;

	if (mds == NULL || !mds->capable || mds->failed ||
	    !purple_account_get_bool(account, X2_PREF_MDS, TRUE))
		return;

	/* A private message to a room occupant (room@service/nick) is not the
	 * room: its bare JID would publish the room's last message as displayed */
	if (is_room_pm(js, name))
		return;

	bare = jabber_get_bare_jid(name);
	st = bare ? g_hash_table_lookup(mds->convs, bare) : NULL;
	if (st == NULL || st->last_sid == NULL ||
	    purple_strequal(st->published_sid, st->last_sid)) {
		g_free(bare);
		return;
	}
	now = g_get_monotonic_time();
	if (st->published_at != 0 &&
	    now - st->published_at < X2_MDS_THROTTLE_SEC * G_USEC_PER_SEC) {
		purple_debug_info(LOG, "throttled for %s\n", bare);
		g_free(bare);
		return;
	}

	pubsub = x2_mds_publish_new(bare, st->archive, st->last_sid);
	if (pubsub == NULL) {
		g_free(bare);
		return;
	}
	iq = jabber_iq_new(js, JABBER_IQ_SET);
	xmlnode_insert_child(iq->node, pubsub);
	jabber_iq_set_callback(iq, publish_result_cb, NULL);
	jabber_iq_send(iq);

	purple_debug_info(LOG, "published displayed conv=%s by=%s id=%s\n",
	                  bare, st->archive, st->last_sid);
	g_free(st->published_sid);
	st->published_sid = g_strdup(st->last_sid);
	st->published_at = now;
	g_free(bare);
}
