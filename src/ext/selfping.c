/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file selfping.c XEP-0410 MUC Self-Ping (ARCHITECTURE 7.10, M14.1)
 *
 * A room that silently dropped us (server restart, netsplit, a session the
 * room timed out) looks joined to the user and delivers nothing.  One timer
 * per stream looks at every joined room: when nothing was heard from it for
 * the idle interval, an IQ ping goes to our own occupant JID.  The answer
 * is judged by core/selfping.c; "not joined" rejoins the room with its
 * stored join settings (password, nick) and writes one system notice once
 * the room confirms.  The room archive catches up through the normal
 * chat_joined hook of mam_muc.c, so nothing is missed.
 *
 * Room traffic is observed through the "jabber-receiving-xmlnode" signal
 * and the answers through "jabber-receiving-iq", so no upstream file needs
 * a hook.  Rooms with traffic are never pinged.  No ping goes out while the
 * transport is down (SM resumption, sm_resume.c); the idle clocks restart
 * when it is back.  Leaving a room needs no cleanup: the timer walks the
 * live chats and drops state of rooms that are gone.
 */
#include "xmpp2_internal.h"

#include "conversation.h"
#include "debug.h"
#include "eventloop.h"
#include "signals.h"

#include "core/jid.h"
#include "core/selfping.h"
#include "ext/ext.h"
#include "iq.h"
#include "jutil.h"
#include "namespaces.h"

#define DBG "xmpp2-selfping"

/* Seconds of silence before a room is pinged (XEP-0410 leaves it open) */
#define SELFPING_IDLE_SECS 600
/* Seconds after which a ping counts as unanswered (no action, ask later) */
#define SELFPING_ANSWER_SECS 30
/* A join that has not been confirmed within this long is not "rejoined" */
#define SELFPING_REJOIN_SECS 120

#ifdef XMPP2_TEST_HOOKS
/* Test hook (cmake -DXMPP2_TEST_HOOKS=ON only): idle interval in seconds,
 * so a test does not wait ten minutes (tests/integration/test_selfping.sh) */
#define SELFPING_IDLE_ENV "XMPP2_TEST_SELFPING_SECS"
#endif

typedef struct {
	gint64 seen;          /* monotonic us of the last stanza from the room */
	gint64 pinged;        /* us of the last ping, 0 for none */
	gint64 rejoin_at;     /* us of our rejoin, 0 when none is open */
} RoomState;

typedef struct {
	char *room;           /* key in js->chats */
	char *occupant;       /* room@service/nick as pinged */
	gint64 sent;
} Pending;

typedef struct {
	JabberStream *js;
	guint timer;
	GHashTable *rooms;    /* room bare JID -> RoomState */
	GHashTable *pending;  /* iq id -> Pending */
} SelfpingState;

extern const X2Ext x2_ext_selfping;

/* instance and handle of the signal connections, see plugin_init */
static int signal_handle;
static gboolean signals_connected;

static SelfpingState *
get_state(JabberStream *js)
{
	return (js != NULL && js->x2 != NULL) ?
	       x2_ext_get_priv(js, &x2_ext_selfping) : NULL;
}

static gint64
idle_us(void)
{
	gint64 secs = SELFPING_IDLE_SECS;

#ifdef XMPP2_TEST_HOOKS
	const char *env = g_getenv(SELFPING_IDLE_ENV);

	if (env != NULL && atoi(env) > 0)
		secs = atoi(env);
#endif
	return secs * G_USEC_PER_SEC;
}

static void
pending_free(gpointer data)
{
	Pending *p = data;

	g_free(p->room);
	g_free(p->occupant);
	g_free(p);
}

static RoomState *
room_state(SelfpingState *st, const char *room, gint64 now)
{
	RoomState *rs = g_hash_table_lookup(st->rooms, room);

	if (rs == NULL) {
		rs = g_new0(RoomState, 1);
		rs->seen = now;
		g_hash_table_insert(st->rooms, g_strdup(room), rs);
	}
	return rs;
}

static char *
room_key(const JabberChat *chat)
{
	return g_strdup_printf("%s@%s", chat->room, chat->server);
}

/* A room we may judge: fully joined and not being left */
static gboolean
chat_is_settled(const JabberChat *chat)
{
	return chat != NULL && chat->muc && chat->conv != NULL &&
	       !chat->left && chat->joined > 0;
}

/* ---- answers ---- */

static void
rejoin(SelfpingState *st, JabberChat *chat, RoomState *rs, gint64 now)
{
	purple_debug_info(DBG, "room %s@%s: not joined any more, rejoining\n",
	                  chat->room, chat->server);
	rs->rejoin_at = now;
	/* the join presence is a new join: chat_joined fires again (MAM
	 * catch-up) and the roster is rebuilt from the room's presences */
	chat->joined = 0;
	purple_conv_chat_clear_users(PURPLE_CONV_CHAT(chat->conv));
	g_hash_table_remove_all(chat->members);
	jabber_chat_send_join(chat);
}

static void
handle_verdict(SelfpingState *st, const char *room, X2SelfpingVerdict v)
{
	JabberChat *chat;
	JabberID *jid = jabber_id_new(room);
	RoomState *rs;
	gint64 now = g_get_monotonic_time();

	chat = jid ? jabber_chat_find(st->js, jid->node, jid->domain) : NULL;
	if (jid != NULL)
		jabber_id_free(jid);
	if (!chat_is_settled(chat)) {
		purple_debug_info(DBG, "room %s: answer for a room that is no "
		                  "longer joined, ignored\n", room);
		return;
	}
	rs = room_state(st, room, now);

	switch (v) {
	case X2_SELFPING_JOINED:
		purple_debug_info(DBG, "room %s: still joined\n", room);
		rs->seen = now;
		break;
	case X2_SELFPING_LOST:
		rejoin(st, chat, rs, now);
		break;
	case X2_SELFPING_RETRY:
		purple_debug_info(DBG, "room %s: inconclusive, will ask "
		                  "again\n", room);
		break;
	case X2_SELFPING_IGNORE:
		break;
	}
}

static gboolean
iq_cb(PurpleConnection *gc, const char *type, const char *id,
      const char *from, xmlnode *packet, gpointer data)
{
	SelfpingState *st = get_state(purple_connection_get_protocol_data(gc));
	gboolean is_error;
	Pending *p;
	X2SelfpingVerdict v;
	char *cond = NULL;

	if (st == NULL || id == NULL || type == NULL)
		return FALSE;
	is_error = purple_strequal(type, "error");
	if (!is_error && !purple_strequal(type, "result"))
		return FALSE;
	p = g_hash_table_lookup(st->pending, id);
	if (p == NULL)
		return FALSE;

	if (is_error)
		cond = x2_selfping_error_condition(packet);
	v = x2_selfping_classify(p->occupant, from, is_error, cond);
	purple_debug_info(DBG, "room %s: %s from %s (%s) -> %s\n", p->room,
	                  type, from ? from : "(none)",
	                  cond ? cond : "no condition",
	                  v == X2_SELFPING_JOINED ? "joined" :
	                  v == X2_SELFPING_LOST ? "lost" :
	                  v == X2_SELFPING_RETRY ? "retry" : "ignored");
	g_free(cond);
	if (v == X2_SELFPING_IGNORE)
		return FALSE;

	handle_verdict(st, p->room, v);
	g_hash_table_remove(st->pending, id);
	return TRUE;
}

/* ---- traffic ---- */

/* Any stanza from a room (or an occupant of it) proves the room is alive */
static void
xmlnode_cb(PurpleConnection *gc, xmlnode **packet, gpointer data)
{
	SelfpingState *st = get_state(purple_connection_get_protocol_data(gc));
	const char *from;
	char *bare;
	RoomState *rs;

	if (st == NULL || packet == NULL || *packet == NULL ||
	    g_hash_table_size(st->rooms) == 0)
		return;
	from = xmlnode_get_attrib(*packet, "from");
	if (from == NULL)
		return;
	bare = x2_jid_bare(from);
	if (bare == NULL)
		return;
	{
		char *key = g_ascii_strdown(bare, -1);

		rs = g_hash_table_lookup(st->rooms, key);
		g_free(key);
	}
	g_free(bare);
	if (rs != NULL)
		rs->seen = g_get_monotonic_time();
}

/* ---- the timer ---- */

static void
send_ping(SelfpingState *st, JabberChat *chat, const char *room,
          RoomState *rs, gint64 now)
{
	JabberStream *js = st->js;
	JabberIq *iq = jabber_iq_new(js, JABBER_IQ_GET);
	xmlnode *ping;
	Pending *p = g_new0(Pending, 1);

	p->room = g_strdup(room);
	p->occupant = g_strdup_printf("%s@%s/%s", chat->room, chat->server,
	                              chat->handle);
	p->sent = now;
	xmlnode_set_attrib(iq->node, "to", p->occupant);
	ping = xmlnode_new_child(iq->node, "ping");
	xmlnode_set_namespace(ping, NS_PING);
	g_hash_table_insert(st->pending, g_strdup(iq->id), p);
	rs->pinged = now;
	purple_debug_info(DBG, "room %s: idle, pinging %s\n", room,
	                  p->occupant);
	jabber_iq_send(iq);
}

static gboolean
pending_expired(gpointer key, gpointer value, gpointer data)
{
	const Pending *p = value;
	gint64 now = GPOINTER_TO_SIZE(data);

	(void)key;
	if (now - p->sent < SELFPING_ANSWER_SECS * G_USEC_PER_SEC)
		return FALSE;
	purple_debug_info(DBG, "room %s: no answer, will ask again\n",
	                  p->room);
	return TRUE;
}

static gboolean
room_in_pending(SelfpingState *st, const char *room)
{
	GHashTableIter it;
	gpointer v;

	g_hash_table_iter_init(&it, st->pending);
	while (g_hash_table_iter_next(&it, NULL, &v))
		if (purple_strequal(((Pending *)v)->room, room))
			return TRUE;
	return FALSE;
}

static gboolean
tick_cb(gpointer data)
{
	JabberStream *js = data;
	SelfpingState *st = get_state(js);
	gint64 now = g_get_monotonic_time();
	gint64 idle = idle_us();
	GHashTableIter it;
	gpointer k, v;
	GList *gone = NULL, *l;

	if (st == NULL || js->chats == NULL)
		return TRUE;

	/* time spent without a transport says nothing about the rooms */
	if (js->transport_down || js->state != JABBER_STREAM_CONNECTED) {
		g_hash_table_iter_init(&it, st->rooms);
		while (g_hash_table_iter_next(&it, NULL, &v))
			((RoomState *)v)->seen = now;
		return TRUE;
	}

	g_hash_table_foreach_remove(st->pending, pending_expired,
	                            GSIZE_TO_POINTER(now));

	g_hash_table_iter_init(&it, js->chats);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		JabberChat *chat = v;
		RoomState *rs;

		if (!chat_is_settled(chat))
			continue;
		rs = room_state(st, k, now);
		if (x2_selfping_due(now, rs->seen, rs->pinged, idle) &&
		    !room_in_pending(st, k))
			send_ping(st, chat, k, rs, now);
	}

	/* rooms that were left or destroyed since the last tick */
	g_hash_table_iter_init(&it, st->rooms);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		JabberChat *chat = g_hash_table_lookup(js->chats, k);

		if (chat == NULL || chat->left)
			gone = g_list_prepend(gone, k);
	}
	for (l = gone; l != NULL; l = l->next)
		g_hash_table_remove(st->rooms, l->data);
	g_list_free(gone);
	return TRUE;
}

static guint
tick_secs(void)
{
	gint64 secs = idle_us() / G_USEC_PER_SEC / 4;

	return (guint)CLAMP(secs, 1, 30);
}

static void
stop_timer(SelfpingState *st)
{
	if (st != NULL && st->timer != 0) {
		purple_timeout_remove(st->timer);
		st->timer = 0;
	}
}

/* ---- hooks ---- */

static void
selfping_plugin_init(PurplePlugin *plugin)
{
	if (purple_signal_connect(plugin, "jabber-receiving-xmlnode",
	                          &signal_handle,
	                          PURPLE_CALLBACK(xmlnode_cb), NULL) == 0 ||
	    purple_signal_connect(plugin, "jabber-receiving-iq", &signal_handle,
	                          PURPLE_CALLBACK(iq_cb), NULL) == 0) {
		purple_debug_error(DBG, "cannot connect to the stanza signals\n");
		purple_signals_disconnect_by_handle(&signal_handle);
		return;
	}
	signals_connected = TRUE;
}

static void
selfping_plugin_uninit(PurplePlugin *plugin)
{
	if (signals_connected)
		purple_signals_disconnect_by_handle(&signal_handle);
	signals_connected = FALSE;
}

static void
selfping_stream_new(JabberStream *js)
{
	SelfpingState *st = g_new0(SelfpingState, 1);

	st->js = js;
	st->rooms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                  g_free);
	st->pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    pending_free);
	x2_ext_set_priv(js, &x2_ext_selfping, st);
}

static void
selfping_session_ready(JabberStream *js)
{
	SelfpingState *st = get_state(js);

	if (st != NULL && st->timer == 0 && signals_connected)
		st->timer = purple_timeout_add_seconds(tick_secs(), tick_cb, js);
}

static void
selfping_stream_closing(JabberStream *js)
{
	stop_timer(get_state(js));
}

static void
selfping_stream_free(JabberStream *js)
{
	SelfpingState *st = get_state(js);

	if (st == NULL)
		return;
	stop_timer(st);
	g_hash_table_destroy(st->rooms);
	g_hash_table_destroy(st->pending);
	g_free(st);
	x2_ext_set_priv(js, &x2_ext_selfping, NULL);
}

/* Our first self-presence after a join: confirms a rejoin we started */
static void
selfping_chat_joined(JabberStream *js, JabberChat *chat)
{
	SelfpingState *st = get_state(js);
	gint64 now = g_get_monotonic_time();
	char *key;
	RoomState *rs;

	if (st == NULL)
		return;
	key = room_key(chat);
	rs = room_state(st, key, now);
	rs->seen = now;
	rs->pinged = 0;
	if (rs->rejoin_at != 0 &&
	    now - rs->rejoin_at < SELFPING_REJOIN_SECS * G_USEC_PER_SEC &&
	    chat->conv != NULL)
		purple_conv_chat_write(PURPLE_CONV_CHAT(chat->conv), "",
			_("Rejoined room after a lost connection"),
			PURPLE_MESSAGE_SYSTEM, time(NULL));
	rs->rejoin_at = 0;
	g_free(key);
}

const X2Ext x2_ext_selfping = {
	.name = "selfping",
	.plugin_init = selfping_plugin_init,
	.plugin_uninit = selfping_plugin_uninit,
	.stream_new = selfping_stream_new,
	.stream_free = selfping_stream_free,
	.session_ready = selfping_session_ready,
	.stream_closing = selfping_stream_closing,
	.chat_joined = selfping_chat_joined,
};
