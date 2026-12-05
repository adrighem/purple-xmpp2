/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/*
 * Unit tests of the message reference module (ext/msgref.c) inside the real
 * pipeline (ext/ext.c, ext/msgctx.c) next to the correction module, whose
 * log it shares: reactions, retractions, moderation, replies and the
 * bookkeeping behind /react and /retract.  Delivery and the conversation
 * writes are stubbed; the notice texts are the real ones (msgref_text.c).
 */
#include <string.h>

#include "x2test.h"

#include "chat.h"
#include "core/replace_parse.h"
#include "ext/correct.h"
#include "ext/ext.h"
#include "ext/msgctx.h"
#include "ext/msgref.h"
#include "jutil.h"
#include "message.h"

#define ME "alice@localhost"
#define ROOM "room@conference.localhost"

const X2Ext *const x2_test_exts[] = { &x2_ext_msgref, &x2_ext_correct, NULL };

/* ---- stubs ---- */

static struct {
	int count;
	char *body;
	int notices;
	char *notice;
	gboolean notice_room;
} seen;

void
jabber_message_deliver(JabberStream *js, X2Msg *ctx)
{
	xmlnode *b = xmlnode_get_child(ctx->msg, "body");

	seen.count++;
	g_free(seen.body);
	seen.body = b ? xmlnode_get_data(b) : NULL;
}

void
x2_msgref_notice(JabberStream *js, const char *peer, gboolean groupchat,
                 time_t ts, gboolean delayed, const char *markup)
{
	seen.notices++;
	g_free(seen.notice);
	seen.notice = g_strdup(markup);
	seen.notice_room = groupchat;
}

/* "You" for our own from another device, else the resource or bare JID */
char *
x2_msgref_display_name(JabberStream *js, const X2Msg *m, const char *from)
{
	const char *slash = strchr(from, '/');
	gboolean room = purple_strequal(xmlnode_get_attrib(m->msg, "type"),
	                                "groupchat");

	if (m->dir == X2_DIR_OUT && !room)
		return g_strdup("You");
	if (room)
		return g_strdup(slash ? slash + 1 : from);
	return slash ? g_strndup(from, slash - from) : g_strdup(from);
}

static gboolean room_has_occupant_id;

gboolean
x2_mam_room_has_occupant_id(JabberStream *js, const char *room)
{
	return room_has_occupant_id;
}

static JabberChat own_chat;

JabberChat *
jabber_chat_find(JabberStream *js, const char *room, const char *server)
{
	return own_chat.handle != NULL ? &own_chat : NULL;
}

void
jabber_add_feature(const char *namespace, JabberFeatureEnabled cb)
{
}

void
jabber_remove_feature(const char *namespace)
{
}

void
x2_correct_cmd_register(void)
{
}

void
x2_correct_cmd_unregister(void)
{
}

void
x2_msgref_cmd_register(void)
{
}

void
x2_msgref_cmd_unregister(void)
{
}

/* ---- fixture ---- */

typedef struct {
	JabberStream *js;
} Fixture;

static void
setup(Fixture *f, gconstpointer data)
{
	f->js = g_new0(JabberStream, 1);
	f->js->user = jabber_id_new(ME "/desk");
	x2_ext_stream_new(f->js);
	/* the room stamps stanza-ids and the account archive too */
	x2_ext_archive_trust(f->js, ME);
	x2_ext_archive_trust(f->js, ROOM);
	memset(&seen, 0, sizeof(seen));
	room_has_occupant_id = TRUE;
	own_chat.handle = NULL;
}

static void
teardown(Fixture *f, gconstpointer data)
{
	x2_ext_stream_free(f->js);
	jabber_id_free(f->js->user);
	g_free(f->js);
	g_free(seen.body);
	g_free(seen.notice);
}

static void
receive(Fixture *f, const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);

	g_assert_nonnull(n);
	x2_msg_receive(f->js, n);
	xmlnode_free(n);
}

/* a message we sent from another device, as a carbon would deliver it */
static void
receive_out(Fixture *f, const char *xml)
{
	xmlnode *n = xmlnode_from_str(xml, -1);
	X2Msg *m;

	g_assert_nonnull(n);
	m = x2_msg_new(f->js, n);
	x2_msg_set_inner(f->js, m, n, X2_SRC_CARBON, X2_DIR_OUT, NULL);
	x2_ext_inbound(f->js, m);
	x2_msg_free(m);
	xmlnode_free(n);
}

#define CHAT(from, id, extra, body) \
	"<message xmlns='jabber:client' type='chat' from='" from "' " \
	"to='alice@localhost/desk' id='" id "'><body>" body "</body>" extra \
	"</message>"
#define CHAT_NOBODY(from, id, extra) \
	"<message xmlns='jabber:client' type='chat' from='" from "' " \
	"to='alice@localhost/desk' id='" id "'>" extra "</message>"
#define REACT(target, emojis) \
	"<reactions xmlns='urn:xmpp:reactions:0' id='" target "'>" emojis \
	"</reactions>"
#define REPLACE(id) "<replace xmlns='urn:xmpp:message-correct:0' id='" id "'/>"
#define EM(e) "<reaction>" e "</reaction>"
#define THUMB "\xF0\x9F\x91\x8D"
#define PARTY "\xF0\x9F\x8E\x89"
#define Q(s) "\xE2\x80\x9C" s "\xE2\x80\x9D"
#define GROUP(nick, id, extra, body) \
	"<message xmlns='jabber:client' type='groupchat' " \
	"from='" ROOM "/" nick "' id='" id "'>" \
	"<body>" body "</body>" extra "</message>"
#define GROUP_NOBODY(nick, id, extra) \
	"<message xmlns='jabber:client' type='groupchat' " \
	"from='" ROOM "/" nick "' id='" id "'>" extra "</message>"
#define SID(id) "<stanza-id xmlns='urn:xmpp:sid:0' by='" ROOM "' id='" id "'/>"
#define OCC(id) "<occupant-id xmlns='urn:xmpp:occupant-id:0' id='" id "'/>"
#define DELAY(stamp) "<delay xmlns='urn:xmpp:delay' stamp='" stamp "'/>"

/* ---- reactions ---- */

static void
test_reaction_consumed_and_shown(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello there"));
	g_assert_cmpint(seen.count, ==, 1);
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1",
	                       REACT("m1", EM(THUMB))));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 1);
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB " to: " Q("hello there"));
	g_assert_false(seen.notice_room);
}

static void
test_reaction_unknown_message(Fixture *f, gconstpointer data)
{
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1",
	                       REACT("nope", EM(THUMB))));
	g_assert_cmpint(seen.count, ==, 0);
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB " to a message");
}

static void
test_reaction_with_fallback_body_consumed(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive(f, CHAT("bob@localhost/p", "r1",
	                REACT("m1", EM(THUMB)), "bob reacted"));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_reaction_replaces_previous_set(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("m1", EM(THUMB))));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r2",
	                       REACT("m1", EM(THUMB) EM(PARTY))));
	g_assert_cmpint(seen.notices, ==, 2);
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB PARTY " to: " Q("hello"));
	/* the same set again (a duplicate, a second device): silent */
	receive(f, CHAT_NOBODY("bob@localhost/q", "r3",
	                       REACT("m1", EM(PARTY) EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 2);
	/* an empty set takes them back */
	receive(f, CHAT_NOBODY("bob@localhost/p", "r4", REACT("m1", "")));
	g_assert_cmpint(seen.notices, ==, 3);
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost removed their reactions to: " Q("hello"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r5", REACT("m1", "")));
	g_assert_cmpint(seen.notices, ==, 3);
}

static void
test_reaction_sets_are_per_sender(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("m1", EM(THUMB))));
	receive(f, CHAT_NOBODY("carol@localhost/p", "r2", REACT("m1", EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 2);
}

static void
test_delayed_older_reaction_ignored(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("m1", EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 1);
	/* an archived set from long ago does not undo the newer one */
	receive(f, CHAT_NOBODY("bob@localhost/p", "r0",
	                       REACT("m1", EM(PARTY)) DELAY("2020-01-01T00:00:00Z")));
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_invalid_reactions_dropped(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1",
	                       REACT("m1", EM("hello") EM(THUMB) EM("a b"))));
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB " to: " Q("hello"));
}

static void
test_reaction_text_is_escaped(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "&lt;b&gt;hi&lt;/b&gt; &amp; bye"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("m1", EM(THUMB))));
	g_assert_cmpstr(seen.notice, ==, "bob@localhost reacted " THUMB " to: "
	                Q("&lt;b&gt;hi&lt;/b&gt; &amp; bye"));
}

static void
test_reaction_error_stanza_passes(Fixture *f, gconstpointer data)
{
	receive(f, "<message xmlns='jabber:client' type='error' "
	           "from='bob@localhost/p' id='e1'><error type='cancel'>"
	           "<not-acceptable xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/>"
	           "</error></message>");
	g_assert_cmpint(seen.notices, ==, 0);
}

static void
test_own_reaction_from_other_device(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "hello"));
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o1'>"
	               REACT("m1", EM(THUMB)) "</message>");
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpstr(seen.notice, ==, "You reacted " THUMB " to: " Q("hello"));
}

static void
test_reaction_to_stanza_id_in_room(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "room hello"));
	receive(f, GROUP_NOBODY("carol", "g2", REACT("S1", EM(THUMB))));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_true(seen.notice_room);
	g_assert_cmpstr(seen.notice, ==,
	                "carol reacted " THUMB " to: " Q("room hello"));
}

static void
test_room_reaction_set_survives_nick_change(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "room hello"));
	receive(f, GROUP_NOBODY("carol", "g2", OCC("C") REACT("S1", EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 1);
	/* the same occupant under a new nick: the set is replaced, not added */
	receive(f, GROUP_NOBODY("caro", "g3", OCC("C") REACT("S1", EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 1);
	receive(f, GROUP_NOBODY("caro", "g4", OCC("C") REACT("S1", EM(PARTY))));
	g_assert_cmpint(seen.notices, ==, 2);
	g_assert_cmpstr(seen.notice, ==,
	                "caro reacted " PARTY " to: " Q("room hello"));
}

static void
test_room_occupant_id_ignored_without_room_support(Fixture *f, gconstpointer data)
{
	room_has_occupant_id = FALSE;
	receive(f, GROUP("bob", "g1", SID("S1"), "room hello"));
	receive(f, GROUP_NOBODY("carol", "g2", OCC("X") REACT("S1", EM(THUMB))));
	/* a second occupant claiming the same id is a different sender */
	receive(f, GROUP_NOBODY("mallory", "g3", OCC("X") REACT("S1", EM(THUMB))));
	g_assert_cmpint(seen.notices, ==, 2);
}

static void
test_room_reaction_without_nick_ignored(Fixture *f, gconstpointer data)
{
	receive(f, "<message xmlns='jabber:client' type='groupchat' from='" ROOM
	           "' id='g1'>" REACT("S1", EM(THUMB)) "</message>");
	g_assert_cmpint(seen.count, ==, 0);
	g_assert_cmpint(seen.notices, ==, 0);
}

/* ---- retraction and moderation ---- */

#define RETRACT(id) "<retract xmlns='urn:xmpp:message-retract:1' id='" id "'/>"
#define FALLBACK_RETRACT \
	"<fallback xmlns='urn:xmpp:fallback:0' " \
	"for='urn:xmpp:message-retract:1'/>"
#define MODERATED(by, inner) \
	"<moderated xmlns='urn:xmpp:message-moderate:1' by='" by "'>" \
	"<occupant-id xmlns='urn:xmpp:occupant-id:0' id='MOD'/></moderated>" inner
#define MODERATION(id, by, reason) \
	"<message xmlns='jabber:client' type='groupchat' from='" ROOM "' " \
	"id='mod1'><retract xmlns='urn:xmpp:message-retract:1' id='" id "'>" \
	MODERATED(by, "<reason>" reason "</reason>") "</retract></message>"

static void
test_retraction_by_author(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "oops wrong chat"));
	receive(f, CHAT("bob@localhost/p", "r1",
	                RETRACT("m1") FALLBACK_RETRACT,
	                "/me retracted a previous message, but it's unsupported "
	                "by your client."));
	/* the fallback body is never shown */
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpstr(seen.body, ==, "oops wrong chat");
	g_assert_cmpint(seen.notices, ==, 1);
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost retracted a message: " Q("oops wrong chat"));
	/* the same retraction again (archive copy): silent */
	receive(f, CHAT_NOBODY("bob@localhost/q", "r2", RETRACT("m1")));
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_retraction_with_replace_is_only_a_retraction(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "text"));
	receive(f, CHAT("bob@localhost/p", "r1",
	                RETRACT("m1") REPLACE("m1"), "ignored"));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_retraction_of_foreign_message_dropped(Fixture *f, gconstpointer data)
{
	/* in the conversation with bob, bob cannot retract what we wrote */
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o1'>"
	               "<body>mine</body></message>");
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", RETRACT("o1")));
	g_assert_cmpint(seen.notices, ==, 0);
	/* a message of another conversation is unknown here: only the sender
	 * is named, never the text */
	receive(f, CHAT("carol@localhost/p", "c1", "", "carol says"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r2", RETRACT("c1")));
	g_assert_cmpstr(seen.notice, ==, "bob@localhost retracted a message");
}

static void
test_retraction_of_unknown_message_names_only_the_sender(Fixture *f,
                                                         gconstpointer data)
{
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", RETRACT("never-seen")));
	g_assert_cmpint(seen.count, ==, 0);
	g_assert_cmpstr(seen.notice, ==, "bob@localhost retracted a message");
}

static void
test_retraction_text_escaped(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "&lt;i&gt;x&lt;/i&gt;"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", RETRACT("m1")));
	g_assert_cmpstr(seen.notice, ==, "bob@localhost retracted a message: "
	                Q("&lt;i&gt;x&lt;/i&gt;"));
}

static void
test_own_retraction_from_other_device(Fixture *f, gconstpointer data)
{
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o1'>"
	               "<body>mine</body></message>");
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o2'>"
	               RETRACT("o1") "</message>");
	g_assert_cmpstr(seen.notice, ==, "You retracted a message: " Q("mine"));
}

static void
test_room_retraction_by_author_stanza_id(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "room oops"));
	/* another occupant cannot retract it */
	receive(f, GROUP_NOBODY("mallory", "g2", RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 0);
	receive(f, GROUP_NOBODY("bob", "g3", RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 1);
	g_assert_true(seen.notice_room);
	g_assert_cmpstr(seen.notice, ==,
	                "bob retracted a message: " Q("room oops"));
}

static void
test_room_retraction_occupant_id(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1") OCC("B"), "room oops"));
	/* somebody who took bob's old nick is not the author */
	receive(f, GROUP_NOBODY("bob", "g2", OCC("X") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 0);
	/* the author under a new nick is */
	receive(f, GROUP_NOBODY("robert", "g3", OCC("B") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 1);
	g_assert_cmpstr(seen.notice, ==,
	                "robert retracted a message: " Q("room oops"));
}

static void
test_room_retraction_occupant_id_needs_room_support(Fixture *f, gconstpointer data)
{
	room_has_occupant_id = FALSE;
	receive(f, GROUP("bob", "g1", SID("S1") OCC("B"), "room oops"));
	/* mallory claims bob's occupant-id: the room does not strip those */
	receive(f, GROUP_NOBODY("mallory", "g2", OCC("B") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 0);
	receive(f, GROUP_NOBODY("bob", "g3", OCC("Z") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_room_itself_cannot_retract_as_author(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "room oops"));
	receive(f, "<message xmlns='jabber:client' type='groupchat' from='" ROOM
	           "' id='g2'>" RETRACT("S1") "</message>");
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 0);
}

static void
test_moderation_by_room(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "buy my stuff"));
	receive(f, MODERATION("S1", ROOM "/carol", "spam"));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 1);
	g_assert_true(seen.notice_room);
	g_assert_cmpstr(seen.notice, ==, "Message from bob removed by moderator "
	                "carol (spam): " Q("buy my stuff"));
	/* once */
	receive(f, MODERATION("S1", ROOM "/carol", "spam"));
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_moderation_unknown_message_and_no_reason(Fixture *f, gconstpointer data)
{
	receive(f, "<message xmlns='jabber:client' type='groupchat' from='" ROOM
	           "' id='m'><retract xmlns='urn:xmpp:message-retract:1' id='S7'>"
	           "<moderated xmlns='urn:xmpp:message-moderate:1'/></retract>"
	           "</message>");
	g_assert_cmpstr(seen.notice, ==, "A message was removed by a moderator");
}

static void
test_moderation_reason_escaped(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "x"));
	receive(f, MODERATION("S1", ROOM "/carol", "&lt;b&gt;bad&lt;/b&gt;"));
	g_assert_cmpstr(seen.notice, ==, "Message from bob removed by moderator "
	                "carol (&lt;b&gt;bad&lt;/b&gt;): " Q("x"));
}

static void
test_moderation_by_other_room_names_no_moderator(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "x"));
	receive(f, MODERATION("S1", "other@elsewhere/carol", "r"));
	g_assert_cmpstr(seen.notice, ==,
	                "Message from bob removed by a moderator (r): " Q("x"));
}

static void
test_moderation_from_occupant_dropped(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "x"));
	/* mallory dresses up as the room, but the sender is room/mallory */
	receive(f, "<message xmlns='jabber:client' type='groupchat' from='" ROOM
	           "/mallory' id='f'><retract xmlns='urn:xmpp:message-retract:1' "
	           "id='S1'><moderated xmlns='urn:xmpp:message-moderate:1' by='"
	           ROOM "/carol'/></retract></message>");
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpint(seen.notices, ==, 0);
}

static void
test_moderation_in_1to1_dropped(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "x"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "f",
	        "<retract xmlns='urn:xmpp:message-retract:1' id='m1'>"
	        "<moderated xmlns='urn:xmpp:message-moderate:1' "
	        "by='bob@localhost/p'/></retract>"));
	g_assert_cmpint(seen.notices, ==, 0);
}

static void
test_moderation_experimental_form(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "x"));
	receive(f, "<message xmlns='jabber:client' type='groupchat' from='" ROOM
	           "' id='m'><apply-to xmlns='urn:xmpp:fasten:0' id='S1'>"
	           "<moderated xmlns='urn:xmpp:message-moderate:0' by='" ROOM
	           "/carol'><retract xmlns='urn:xmpp:message-retract:0'/>"
	           "<reason>old</reason></moderated></apply-to></message>");
	g_assert_cmpstr(seen.notice, ==, "Message from bob removed by moderator "
	                "carol (old): " Q("x"));
}

/* ---- replies ---- */

#define ARROW "\xE2\x86\xAA"
#define REPLY(id) "<reply xmlns='urn:xmpp:reply:0' id='" id "' to='x@y'/>"
#define REPLY_FB(end) \
	"<fallback xmlns='urn:xmpp:fallback:0' for='urn:xmpp:reply:0'>" \
	"<body start='0' end='" end "'/></fallback>"

static void
test_reply_known_original_clean_quote(Fixture *f, gconstpointer data)
{
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o1'>"
	               "<body>Meet at noon?</body></message>");
	receive(f, CHAT("bob@localhost/p", "m1", REPLY("o1") REPLY_FB("29"),
	                "&gt; You wrote:\n&gt; Meet at noon?\nSounds good!"));
	g_assert_cmpint(seen.count, ==, 1);
	g_assert_cmpstr(seen.body, ==,
	                ARROW " You: " Q("Meet at noon?") "\nSounds good!");
}

static void
test_reply_unknown_original_uses_fallback_text(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", REPLY("nope") REPLY_FB("33"),
	                "&gt; Anna wrote:\n&gt; Hi, how are you?\nGreat"));
	g_assert_cmpstr(seen.body, ==,
	                ARROW " " Q("Hi, how are you?") "\nGreat");
}

static void
test_reply_without_fallback_known_original(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "original"));
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("m1"), "answer"));
	g_assert_cmpstr(seen.body, ==,
	                ARROW " bob@localhost: " Q("original") "\nanswer");
}

static void
test_reply_without_fallback_unknown_original_unchanged(Fixture *f,
                                                       gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("nope"), "answer"));
	g_assert_cmpstr(seen.body, ==, "answer");
}

static void
test_reply_invalid_fallback_range_keeps_text(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", REPLY("nope") REPLY_FB("999"),
	                "&gt; quote\nanswer"));
	/* nothing was cut, nothing to quote from: the message as sent */
	g_assert_cmpstr(seen.body, ==, "> quote\nanswer");
}

static void
test_reply_fallback_for_other_extension_stays(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m2",
	        REPLY("nope") "<fallback xmlns='urn:xmpp:fallback:0' "
	        "for='urn:other'><body start='0' end='3'/></fallback>",
	        "abcdef"));
	g_assert_cmpstr(seen.body, ==, "abcdef");
}

static void
test_reply_fallback_in_code_points(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "q"));
	/* two emoji (2 code points) and a newline are the fallback */
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("m1") REPLY_FB("3"),
	                THUMB PARTY "\nanswer"));
	g_assert_cmpstr(seen.body, ==,
	                ARROW " bob@localhost: " Q("q") "\nanswer");
}

static void
test_reply_drops_xhtml_and_keeps_text_plain(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "&lt;b&gt;orig&lt;/b&gt;"));
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("m1")
	        "<html xmlns='http://jabber.org/protocol/xhtml-im'>"
	        "<body xmlns='http://www.w3.org/1999/xhtml'>answer</body></html>",
	        "answer"));
	/* plain text in <body/>: the delivery code escapes it, so no markup of
	 * the original can come alive through the quote */
	g_assert_cmpstr(seen.body, ==,
	                ARROW " bob@localhost: " Q("<b>orig</b>") "\nanswer");
}

static void
test_reply_text_is_what_later_quotes_show(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "orig"));
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("m1"), "Sounds good!"));
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("m2", EM(THUMB))));
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB " to: " Q("Sounds good!"));
}

static void
test_reply_in_room_by_stanza_id(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1"), "room question"));
	receive(f, GROUP("carol", "g2", REPLY("S1") REPLY_FB("23"),
	                 "&gt; bob:\n&gt; room question\nanswer"));
	g_assert_cmpstr(seen.body, ==,
	                ARROW " bob: " Q("room question") "\nanswer");
}

static void
test_reply_quote_is_per_conversation(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("carol@localhost/p", "c1", "", "secret of carol"));
	/* bob names carol's message id: unknown in the conversation with bob */
	receive(f, CHAT("bob@localhost/p", "m1", REPLY("c1"), "hi"));
	g_assert_cmpstr(seen.body, ==, "hi");
}

static void
test_reply_correction_marker_goes_first(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", "", "x"));
	receive(f, CHAT("bob@localhost/p", "m2", REPLY("m1"), "y1"));
	receive(f, CHAT("bob@localhost/p", "m3",
	                REPLY("m1") REPLACE("m2"), "y2"));
	g_assert_cmpstr(seen.body, ==, X2_REPLACE_MARKER ARROW " bob@localhost: "
	                Q("x") "\ny2");
}

/* ---- occupant-id: one identity for corrections, reactions, retractions ---- */

static void
test_occupant_id_is_one_identity_for_all_references(Fixture *f,
                                                    gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1") OCC("B"), "orig"));
	g_assert_cmpint(seen.count, ==, 1);

	/* the same occupant under a new nick corrects ... */
	receive(f, GROUP("robert", "g2", REPLACE("g1") OCC("B"), "fixed"));
	g_assert_cmpstr(seen.body, ==, X2_REPLACE_MARKER "fixed");
	/* ... and replaces its reaction set ... */
	receive(f, GROUP_NOBODY("bob", "g3", OCC("B") REACT("S1", EM(THUMB))));
	receive(f, GROUP_NOBODY("robert", "g4", OCC("B") REACT("S1", EM(PARTY))));
	g_assert_cmpint(seen.notices, ==, 2);
	/* ... and retracts, the old nick not needed */
	receive(f, GROUP_NOBODY("robert", "g5", OCC("B") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 3);
	g_assert_cmpstr(seen.notice, ==,
	                "robert retracted a message: " Q("orig"));
}

static void
test_occupant_id_of_another_occupant_changes_nothing(Fixture *f,
                                                     gconstpointer data)
{
	receive(f, GROUP("bob", "g1", SID("S1") OCC("B"), "orig"));
	/* mallory takes bob's nick after bob left: another occupant-id */
	receive(f, GROUP("bob", "g2", REPLACE("g1") OCC("M"), "evil"));
	g_assert_cmpstr(seen.body, ==, "evil");
	receive(f, GROUP_NOBODY("bob", "g3", OCC("M") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 0);
}

static void
test_occupant_id_absent_on_original_is_not_matched_later(Fixture *f,
                                                         gconstpointer data)
{
	/* the original was written without an occupant-id (before the room
	 * stamped them): its author is the nick, so a retraction that arrives
	 * with an occupant-id has another identity and is not accepted */
	receive(f, GROUP("bob", "g1", SID("S1"), "orig"));
	receive(f, GROUP_NOBODY("bob", "g2", OCC("B") RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 0);
	receive(f, GROUP_NOBODY("bob", "g3", RETRACT("S1")));
	g_assert_cmpint(seen.notices, ==, 1);
}

static void
test_occupant_id_is_ignored_in_1to1(Fixture *f, gconstpointer data)
{
	receive(f, CHAT("bob@localhost/p", "m1", OCC("B"), "orig"));
	receive(f, CHAT_NOBODY("bob@localhost/q", "r1", OCC("Z") RETRACT("m1")));
	g_assert_cmpint(seen.notices, ==, 1);
}

/* ---- the message /react and /retract take ---- */

static void
test_last_received_1to1(Fixture *f, gconstpointer data)
{
	g_assert_null(x2_msgref_last_received(f->js, "bob@localhost"));
	receive(f, CHAT("bob@localhost/p", "m1", "", "one"));
	g_assert_cmpstr(x2_msgref_last_received(f->js, "bob@localhost"), ==, "m1");
	/* the origin-id wins over the id */
	receive(f, CHAT("bob@localhost/p", "m2",
	                "<origin-id xmlns='urn:xmpp:sid:0' id='O2'/>", "two"));
	g_assert_cmpstr(x2_msgref_last_received(f->js, "bob@localhost"), ==, "O2");
	/* a correction does not move it, it names the original */
	receive(f, CHAT("bob@localhost/p", "m3",
	                "<replace xmlns='urn:xmpp:message-correct:0' id='O2'/>",
	                "two!"));
	g_assert_cmpstr(x2_msgref_last_received(f->js, "bob@localhost"), ==, "O2");
	/* what we sent from another device is not "received" */
	receive_out(f, "<message xmlns='jabber:client' type='chat' "
	               "from='alice@localhost/phone' to='bob@localhost' id='o1'>"
	               "<body>mine</body></message>");
	g_assert_cmpstr(x2_msgref_last_received(f->js, "bob@localhost"), ==, "O2");
	g_assert_cmpstr(x2_msgref_last_own(f->js, "bob@localhost"), ==, "o1");
}

static void
test_last_received_room_needs_stanza_id(Fixture *f, gconstpointer data)
{
	receive(f, GROUP("bob", "g1", "", "no id from the room"));
	g_assert_null(x2_msgref_last_received(f->js, ROOM));
	receive(f, GROUP("bob", "g2", SID("S2"), "stamped"));
	g_assert_cmpstr(x2_msgref_last_received(f->js, ROOM), ==, "S2");
}

static void
test_untrusted_room_stanza_id_not_used(Fixture *f, gconstpointer data)
{
	/* a stanza-id by someone else than the room is ignored */
	receive(f, GROUP("bob", "g1",
	        "<stanza-id xmlns='urn:xmpp:sid:0' by='evil@x' id='E'/>", "x"));
	g_assert_null(x2_msgref_last_received(f->js, ROOM));
}

static void
test_own_room_message_gets_stanza_id_from_echo(Fixture *f, gconstpointer data)
{
	xmlnode *out = xmlnode_from_str("<message xmlns='jabber:client' "
		"type='groupchat' to='" ROOM "'><body>from me</body></message>", -1);
	X2Out o = { TRUE, TRUE, "my-id" };

	own_chat.handle = (char *)"alicenick";
	x2_ext_outbound(f->js, out, &o);
	xmlnode_free(out);
	g_assert_null(x2_msgref_last_own(f->js, ROOM));
	/* somebody else's message is not the echo */
	receive(f, GROUP("bob", "g1", SID("S9"), "other"));
	g_assert_null(x2_msgref_last_own(f->js, ROOM));
	g_assert_cmpstr(x2_msgref_last_received(f->js, ROOM), ==, "S9");
	/* our echo carries the origin-id we sent and the room's stanza-id */
	receive(f, GROUP("alicenick", "my-id", SID("S10")
	        "<origin-id xmlns='urn:xmpp:sid:0' id='my-id'/>", "from me"));
	g_assert_cmpstr(x2_msgref_last_own(f->js, ROOM), ==, "S10");
	/* our own line is not what /react would take */
	g_assert_cmpstr(x2_msgref_last_received(f->js, ROOM), ==, "S9");
	x2_msgref_forget_own(f->js, ROOM);
	g_assert_null(x2_msgref_last_own(f->js, ROOM));
}

static void
test_outbound_1to1_tracks_own_message(Fixture *f, gconstpointer data)
{
	xmlnode *out = xmlnode_from_str("<message xmlns='jabber:client' "
		"type='chat' to='bob@localhost/p'><body>sent text</body></message>", -1);
	X2Out o = { FALSE, TRUE, "my-1" };

	x2_ext_outbound(f->js, out, &o);
	xmlnode_free(out);
	g_assert_cmpstr(x2_msgref_last_own(f->js, "bob@localhost"), ==, "my-1");
	/* a reaction to our own message quotes it */
	receive(f, CHAT_NOBODY("bob@localhost/p", "r1", REACT("my-1", EM(THUMB))));
	g_assert_cmpstr(seen.notice, ==,
	                "bob@localhost reacted " THUMB " to: " Q("sent text"));
}

static void
test_correction_is_not_an_own_original(Fixture *f, gconstpointer data)
{
	xmlnode *out = xmlnode_from_str("<message xmlns='jabber:client' "
		"type='chat' to='bob@localhost'><body>first</body></message>", -1);
	X2Out o = { FALSE, TRUE, "my-1" };
	X2CorrectState *cs = x2_correct_state(f->js);

	x2_ext_outbound(f->js, out, &o);
	/* while /correct sends, the new id is not the one to retract */
	cs->pending = g_strdup("my-1");
	o.id = "my-2";
	x2_ext_outbound(f->js, out, &o);
	g_free(cs->pending);
	cs->pending = NULL;
	xmlnode_free(out);
	g_assert_cmpstr(x2_msgref_last_own(f->js, "bob@localhost"), ==, "my-1");
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
#define T(name, fn) g_test_add("/msgref/" name, Fixture, NULL, setup, fn, teardown)
	T("reaction/consumed", test_reaction_consumed_and_shown);
	T("reaction/unknown", test_reaction_unknown_message);
	T("reaction/fallback-body", test_reaction_with_fallback_body_consumed);
	T("reaction/replace", test_reaction_replaces_previous_set);
	T("reaction/per-sender", test_reaction_sets_are_per_sender);
	T("reaction/delayed-older", test_delayed_older_reaction_ignored);
	T("reaction/invalid", test_invalid_reactions_dropped);
	T("reaction/escaped", test_reaction_text_is_escaped);
	T("reaction/error", test_reaction_error_stanza_passes);
	T("reaction/own-device", test_own_reaction_from_other_device);
	T("reaction/room-stanza-id", test_reaction_to_stanza_id_in_room);
	T("reaction/room-nick-change", test_room_reaction_set_survives_nick_change);
	T("reaction/room-occupant-id-unsupported",
	  test_room_occupant_id_ignored_without_room_support);
	T("reaction/room-no-nick", test_room_reaction_without_nick_ignored);
	T("retract/author", test_retraction_by_author);
	T("retract/with-replace", test_retraction_with_replace_is_only_a_retraction);
	T("retract/foreign", test_retraction_of_foreign_message_dropped);
	T("retract/unknown", test_retraction_of_unknown_message_names_only_the_sender);
	T("retract/escaped", test_retraction_text_escaped);
	T("retract/own-device", test_own_retraction_from_other_device);
	T("retract/room", test_room_retraction_by_author_stanza_id);
	T("retract/room-occupant-id", test_room_retraction_occupant_id);
	T("retract/room-occupant-id-unsupported",
	  test_room_retraction_occupant_id_needs_room_support);
	T("retract/room-itself", test_room_itself_cannot_retract_as_author);
	T("moderate/room", test_moderation_by_room);
	T("moderate/unknown", test_moderation_unknown_message_and_no_reason);
	T("moderate/escaped", test_moderation_reason_escaped);
	T("moderate/other-room", test_moderation_by_other_room_names_no_moderator);
	T("moderate/occupant", test_moderation_from_occupant_dropped);
	T("moderate/1to1", test_moderation_in_1to1_dropped);
	T("moderate/experimental", test_moderation_experimental_form);
	T("reply/known", test_reply_known_original_clean_quote);
	T("reply/fallback-text", test_reply_unknown_original_uses_fallback_text);
	T("reply/no-fallback", test_reply_without_fallback_known_original);
	T("reply/no-fallback-unknown",
	  test_reply_without_fallback_unknown_original_unchanged);
	T("reply/bad-range", test_reply_invalid_fallback_range_keeps_text);
	T("reply/other-fallback", test_reply_fallback_for_other_extension_stays);
	T("reply/code-points", test_reply_fallback_in_code_points);
	T("reply/xhtml", test_reply_drops_xhtml_and_keeps_text_plain);
	T("reply/later-quotes", test_reply_text_is_what_later_quotes_show);
	T("reply/room", test_reply_in_room_by_stanza_id);
	T("reply/per-conversation", test_reply_quote_is_per_conversation);
	T("reply/correction", test_reply_correction_marker_goes_first);
	T("occupant-id/all-references",
	  test_occupant_id_is_one_identity_for_all_references);
	T("occupant-id/other-occupant",
	  test_occupant_id_of_another_occupant_changes_nothing);
	T("occupant-id/absent-on-original",
	  test_occupant_id_absent_on_original_is_not_matched_later);
	T("occupant-id/1to1", test_occupant_id_is_ignored_in_1to1);
	T("last/1to1", test_last_received_1to1);
	T("last/room-stanza-id", test_last_received_room_needs_stanza_id);
	T("last/untrusted-stanza-id", test_untrusted_room_stanza_id_not_used);
	T("last/own-room-echo", test_own_room_message_gets_stanza_id_from_echo);
	T("last/outbound-1to1", test_outbound_1to1_tracks_own_message);
	T("last/correction", test_correction_is_not_an_own_original);
	return g_test_run();
}
