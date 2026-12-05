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
	T("last/1to1", test_last_received_1to1);
	T("last/room-stanza-id", test_last_received_room_needs_stanza_id);
	T("last/untrusted-stanza-id", test_untrusted_room_stanza_id_not_used);
	T("last/own-room-echo", test_own_room_message_gets_stanza_id_from_echo);
	T("last/outbound-1to1", test_outbound_1to1_tracks_own_message);
	T("last/correction", test_correction_is_not_an_own_original);
	return g_test_run();
}
