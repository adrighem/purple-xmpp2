/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file inlineimg.c Inline images from shared links (XEP-0066, XEP-0363)
 *
 * A message whose body is exactly one image link (typically an HTTP Upload
 * URL, usually repeated in a jabber:x:oob element) is delivered as text like
 * any other message; this module then fetches the link in the background and
 * appends the picture to the conversation as a follow-up line
 * (purple_imgstore + <IMG ID>, PURPLE_MESSAGE_IMAGES).  The conversation is
 * never held back (ARCHITECTURE 7.19), so ordering, dedup, receipts and
 * markers are unaffected by a slow or dead image server.
 *
 * Where: last in the inbound chain, so only messages that will be delivered
 * start a fetch.  Who: policy in want_inbound() (privacy: a fetch tells the
 * server our address).  How much: two fetches at a time, eight waiting, the
 * oldest dropped first, so a MAM catch-up shows the newest pictures only.
 * Everything fetched is untrusted: core/inline_img.c vets type, magic bytes
 * and pixel size before libpurple's image decoder sees the bytes.
 */
#include "xmpp2_internal.h"

#include <string.h>

#include "accountopt.h"
#include "blist.h"
#include "conversation.h"
#include "debug.h"
#include "imgstore.h"

#include "core/inline_img.h"
#include "core/sid.h"
#include "ext/correct.h"
#include "ext/ext.h"
#include "ext/httpget.h"
#include "ext/upload.h"
#include "chat.h"
#include "jutil.h"
#include "namespaces.h"

#define DBG "xmpp2-inlineimg"

extern const X2Ext x2_ext_inlineimg;

/* Account options (ARCHITECTURE 7.19) */
#define X2_IMG_OPT_CONTACTS "inline_images"
#define X2_IMG_OPT_ROOMS    "inline_images_rooms"
#define X2_IMG_OPT_MAX_KIB  "inline_images_max_kib"

/* Fetches in flight, and fetches waiting for a slot */
#define X2_IMG_MAX_ACTIVE 2
#define X2_IMG_MAX_PENDING 8

typedef enum {
	JOB_IM_IN,    /* a contact's message */
	JOB_IM_OUT,   /* a message we sent (other device, or this one) */
	JOB_CHAT      /* a message in a joined room */
} JobKind;

typedef struct {
	JabberStream *js;
	JobKind kind;
	char *url;
	char *conv_name;   /* IM: peer key; CHAT: bare room JID */
	char *alt_name;    /* IM: the JID as it was on the stanza, or NULL */
	char *who;         /* sender: JID (IM_IN), our name (IM_OUT), nick (CHAT) */
	gboolean own;      /* CHAT: our own message (reflection) */
	gboolean remote;   /* IM_OUT: sent from another device (carbon, archive) */
	gboolean delayed;
	time_t ts;
	X2HttpGet *get;
} Job;

/* Own room messages remembered (ids we sent, our occupant-id) */
#define X2_IMG_OWN_MAX 256

typedef struct {
	GQueue pending;    /* Job *, waiting for a slot, oldest first */
	GList *active;     /* Job *, with a fetch in flight */
	GQueue own;        /* char *: "id:<id>" of room messages we sent, and
	                    * "occ:<occupant-id>" of ours as a live room
	                    * message showed it; newest last, bounded */
} ImgState;

static ImgState *
img_state(JabberStream *js)
{
	return js ? x2_ext_get_priv(js, &x2_ext_inlineimg) : NULL;
}

static void
own_remember(ImgState *st, const char *key)
{
	GList *l;

	for (l = st->own.head; l != NULL; l = l->next)
		if (purple_strequal(l->data, key))
			return;
	if (g_queue_get_length(&st->own) >= X2_IMG_OWN_MAX)
		g_free(g_queue_pop_head(&st->own));
	g_queue_push_tail(&st->own, g_strdup(key));
}

static gboolean
own_known(const ImgState *st, const char *key)
{
	GList *l;

	for (l = st->own.head; l != NULL; l = l->next)
		if (purple_strequal(l->data, key))
			return TRUE;
	return FALSE;
}

/* "<prefix><value>" is one of ours? */
static gboolean
own_known_as(const ImgState *st, const char *prefix, const char *value)
{
	char *key;
	gboolean r;

	if (value == NULL || *value == '\0')
		return FALSE;
	key = g_strconcat(prefix, value, NULL);
	r = own_known(st, key);
	g_free(key);
	return r;
}

/* Is the nick of this room message (from room@service/nick) ours? */
static gboolean
room_nick_is_ours(JabberStream *js, const char *from)
{
	JabberID *jid = from ? jabber_id_new(from) : NULL;
	JabberChat *chat;
	const char *mine;
	gboolean r = FALSE;

	if (jid == NULL)
		return FALSE;
	chat = jid->resource && jid->node
	       ? jabber_chat_find(js, jid->node, jid->domain) : NULL;
	if (chat != NULL && chat->conv != NULL) {
		mine = purple_conv_chat_get_nick(PURPLE_CONV_CHAT(chat->conv));
		r = mine != NULL && purple_strequal(mine, jid->resource);
	}
	jabber_id_free(jid);
	return r;
}

/* Our occupant-id, from a live room message under our nick (the room lets
 * only one occupant hold a nick, so it is ours), if the room stamps them */
static void
room_learn_own(JabberStream *js, const X2Msg *m)
{
	ImgState *st = img_state(js);
	char *sender;

	if (st == NULL || m->delayed ||
	    !room_nick_is_ours(js, xmlnode_get_attrib(m->msg, "from")))
		return;
	sender = x2_correct_sender(js, m);
	if (sender != NULL && g_str_has_prefix(sender, "occ:"))
		own_remember(st, sender);
	g_free(sender);
}

/*
 * Is this room message ours?  A live one under our nick is.  A delayed one
 * (join history, MAM) may come from an earlier holder of our nick: it is
 * ours only if its id is one we sent, or its occupant-id (from a room that
 * stamps and strips them) is the one our live messages showed.
 */
static gboolean
room_msg_is_own(JabberStream *js, const X2Msg *m, gboolean nick_is_ours)
{
	ImgState *st = img_state(js);
	char *sender, *origin;
	gboolean own;

	if (!nick_is_ours || st == NULL)
		return FALSE;
	if (!m->delayed)
		return TRUE;
	sender = x2_correct_sender(js, m);
	origin = x2_sid_origin_id(m->msg);
	own = own_known_as(st, "id:", xmlnode_get_attrib(m->msg, "id")) ||
	      own_known_as(st, "id:", origin) ||
	      (sender != NULL && g_str_has_prefix(sender, "occ:") &&
	       own_known(st, sender));
	g_free(origin);
	g_free(sender);
	return own;
}

static void
job_free(Job *job)
{
	g_free(job->url);
	g_free(job->conv_name);
	g_free(job->alt_name);
	g_free(job->who);
	g_free(job);
}

/* ---- showing the picture ---- */

static PurpleConversation *
find_im(PurpleAccount *account, const Job *job)
{
	PurpleConversation *conv;

	conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
	                                             job->conv_name, account);
	if (conv == NULL && job->alt_name != NULL)
		conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
		                                             job->alt_name, account);
	return conv;
}

static gpointer
dup_bytes(const guint8 *data, gsize len)
{
	gpointer copy = g_malloc(len);

	memcpy(copy, data, len);
	return copy;
}

/* Appends the picture; the conversation must still be open. */
static void
show_image(Job *job, const GByteArray *body)
{
	PurpleAccount *account = purple_connection_get_account(job->js->gc);
	PurpleMessageFlags flags = PURPLE_MESSAGE_IMAGES | PURPLE_MESSAGE_NO_LOG;
	X2ImgType type;
	guint w, h;
	int id;
	char *html;

	type = x2_img_sniff(body->data, body->len, &w, &h);
	if (type == X2_IMG_NONE) {
		purple_debug_info(DBG, "not a usable image (%u bytes)\n", body->len);
		return;
	}
	if (job->delayed)
		flags |= PURPLE_MESSAGE_DELAYED;

	if (job->kind == JOB_CHAT) {
		JabberID *jid = jabber_id_new(job->conv_name);
		JabberChat *chat = NULL;

		if (jid != NULL)
			chat = jabber_chat_find(job->js, jid->node, jid->domain);
		jabber_id_free(jid);
		if (chat == NULL || chat->conv == NULL || chat->left)
			return;
		id = purple_imgstore_add_with_id(dup_bytes(body->data, body->len),
		                                 body->len, x2_img_filename(type));
		html = g_strdup_printf("<IMG ID=\"%d\">", id);
		purple_conv_chat_write(PURPLE_CONV_CHAT(chat->conv), job->who, html,
		                       flags | (job->own ? PURPLE_MESSAGE_SEND
		                                         : PURPLE_MESSAGE_RECV),
		                       job->ts);
	} else {
		PurpleConversation *conv = find_im(account, job);

		if (conv == NULL)
			return;  /* closed meanwhile: do not bring it back */
		id = purple_imgstore_add_with_id(dup_bytes(body->data, body->len),
		                                 body->len, x2_img_filename(type));
		html = g_strdup_printf("<IMG ID=\"%d\">", id);
		purple_conv_im_write(PURPLE_CONV_IM(conv), job->who, html,
		                     flags | (job->kind != JOB_IM_OUT
		                              ? PURPLE_MESSAGE_RECV
		                              : PURPLE_MESSAGE_SEND |
		                                (job->remote
		                                 ? PURPLE_MESSAGE_REMOTE_SEND : 0)),
		                     job->ts);
	}
	g_free(html);
	/* the conversation window keeps its own reference while it shows it */
	purple_imgstore_unref_by_id(id);
	purple_debug_info(DBG, "showed a %ux%u picture, %u bytes\n", w, h,
	                  body->len);
}

/* ---- the queue ---- */

static void pump(ImgState *st);

static gboolean
type_ok(const char *t)
{
	return x2_img_type_acceptable(t);
}

static void
job_done(gpointer data, GByteArray *body, const char *error)
{
	Job *job = data;
	ImgState *st = img_state(job->js);

	job->get = NULL;
	if (st != NULL)
		st->active = g_list_remove(st->active, job);
	if (body != NULL) {
		show_image(job, body);
		g_byte_array_free(body, TRUE);
	} else {
		purple_debug_info(DBG, "no picture: %s\n", error ? error : "?");
	}
	job_free(job);
	if (st != NULL)
		pump(st);
}

/*
 * Links to local and private hosts are never fetched (7.19): a link from a
 * contact or a room must not make us send a request into the user's network.
 * The integration tests fetch from the test server on localhost, so a build
 * with test hooks (never a release build) allows it with
 * XMPP2_TEST_ALLOW_LOCAL_IMG=1.
 */
static gboolean
local_ok(void)
{
#ifdef XMPP2_TEST_HOOKS
	return purple_strequal(g_getenv("XMPP2_TEST_ALLOW_LOCAL_IMG"), "1");
#else
	return FALSE;
#endif
}

/* Starts @a job; frees it and returns FALSE if the fetch cannot start. */
static gboolean
job_start(ImgState *st, Job *job)
{
	PurpleAccount *account = purple_connection_get_account(job->js->gc);
	X2HttpGetOpts opts = { 0 };
	GError *err = NULL;

	opts.allow_http = purple_account_get_bool(account,
	                                          X2_UPLOAD_OPT_PLAIN_HTTP, FALSE);
	opts.allow_local = local_ok();
	opts.max_body = x2_img_max_bytes(purple_account_get_int(account,
		X2_IMG_OPT_MAX_KIB, X2_IMG_DEFAULT_MAX_KIB));
	opts.type_ok = type_ok;

	job->get = x2_http_get_start(account, job->url, &opts, job_done, job,
	                             &err);
	if (job->get == NULL) {
		purple_debug_info(DBG, "no fetch: %s\n", err ? err->message : "?");
		g_clear_error(&err);
		job_free(job);
		return FALSE;
	}
	st->active = g_list_prepend(st->active, job);
	return TRUE;
}

static void
pump(ImgState *st)
{
	while (g_list_length(st->active) < X2_IMG_MAX_ACTIVE &&
	       !g_queue_is_empty(&st->pending))
		job_start(st, g_queue_pop_head(&st->pending));
}

static void
enqueue(JabberStream *js, Job *job)
{
	ImgState *st = img_state(js);

	if (st == NULL) {
		job_free(job);
		return;
	}
	g_queue_push_tail(&st->pending, job);
	/* a catch-up shows the newest pictures: drop the oldest waiting */
	while (g_queue_get_length(&st->pending) > X2_IMG_MAX_PENDING) {
		purple_debug_info(DBG, "queue full, dropping the oldest\n");
		job_free(g_queue_pop_head(&st->pending));
	}
	pump(st);
}

/* ---- which messages ---- */

static char *
child_text(xmlnode *msg, const char *name, const char *ns)
{
	xmlnode *c = xmlnode_get_child_with_namespace(msg, name, ns);

	return c ? xmlnode_get_data(c) : NULL;
}

static char *
oob_url_of(xmlnode *msg)
{
	xmlnode *x = xmlnode_get_child_with_namespace(msg, "x", NS_OOB_X_DATA);
	xmlnode *url = x ? xmlnode_get_child(x, "url") : NULL;

	return url ? xmlnode_get_data(url) : NULL;
}

/*
 * The fetch policy of an incoming message (ARCHITECTURE 7.19): contacts of
 * the roster and our own messages from other devices with the first option,
 * room occupants (and private messages inside a room) with the second.
 * Returns the job to run, or NULL.
 */
static Job *
want_inbound(JabberStream *js, X2Msg *m, const char *url)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	const char *type = xmlnode_get_attrib(m->msg, "type");
	const char *from = xmlnode_get_attrib(m->msg, "from");
	gboolean contacts = purple_account_get_bool(account, X2_IMG_OPT_CONTACTS,
	                                            TRUE);
	gboolean rooms = purple_account_get_bool(account, X2_IMG_OPT_ROOMS, FALSE);
	Job *job;
	JabberID *jid;

	if (from == NULL || m->peer == NULL)
		return NULL;
	jid = jabber_id_new(from);
	if (jid == NULL)
		return NULL;

	job = g_new0(Job, 1);
	job->js = js;
	job->url = g_strdup(url);
	job->delayed = m->delayed;
	job->ts = m->ts;

	if (purple_strequal(type, "groupchat")) {
		JabberChat *chat = jid->resource && jid->node
		                   ? jabber_chat_find(js, jid->node, jid->domain)
		                   : NULL;
		const char *mine;

		if (chat == NULL || chat->conv == NULL) {
			goto no;
		}
		mine = purple_conv_chat_get_nick(PURPLE_CONV_CHAT(chat->conv));
		job->own = room_msg_is_own(js, m, mine != NULL &&
		                           purple_strequal(mine, jid->resource));
		if (!(job->own ? contacts : rooms))
			goto no;
		job->kind = JOB_CHAT;
		job->conv_name = g_strdup_printf("%s@%s", jid->node, jid->domain);
		job->who = g_strdup(jid->resource);
	} else if (m->dir == X2_DIR_OUT) {
		if (!contacts)
			goto no;
		job->kind = JOB_IM_OUT;
		job->remote = TRUE;
		job->conv_name = g_strdup(m->peer);
		job->who = g_strdup(purple_account_get_username(account));
	} else {
		gboolean room_pm = jid->node != NULL && jid->resource != NULL &&
		                   jabber_chat_find(js, jid->node, jid->domain) != NULL;

		if (room_pm) {
			if (!rooms)
				goto no;
		} else {
			char *bare = jabber_id_get_bare_jid(jid);
			gboolean known = bare && purple_find_buddy(account, bare);

			g_free(bare);
			if (!contacts || !known)
				goto no;
		}
		job->kind = JOB_IM_IN;
		job->conv_name = g_strdup(m->peer);
		job->alt_name = g_strdup(from);
		job->who = g_strdup(from);
	}
	jabber_id_free(jid);
	return job;

no:
	jabber_id_free(jid);
	job_free(job);
	return NULL;
}

static X2Verdict
inlineimg_inbound(JabberStream *js, X2Msg *m)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	const char *type = xmlnode_get_attrib(m->msg, "type");
	char *body, *oob, *url;
	Job *job;

	if (purple_strequal(type, "groupchat"))
		room_learn_own(js, m);
	if (purple_strequal(type, "error") || purple_strequal(type, "headline") ||
	    (!purple_account_get_bool(account, X2_IMG_OPT_CONTACTS, TRUE) &&
	     !purple_account_get_bool(account, X2_IMG_OPT_ROOMS, FALSE)))
		return X2_PASS;

	body = child_text(m->msg, "body", NS_XMPP_CLIENT);
	oob = oob_url_of(m->msg);
	url = x2_img_candidate(body, oob, purple_account_get_bool(account,
		X2_UPLOAD_OPT_PLAIN_HTTP, FALSE), local_ok());
	g_free(body);
	g_free(oob);
	if (url == NULL)
		return X2_PASS;

	job = want_inbound(js, m, url);
	g_free(url);
	if (job != NULL)
		enqueue(js, job);
	return X2_PASS;
}

/* A link we send ourselves from this device (1:1; a room reflects it back) */
static void
inlineimg_outbound(JabberStream *js, xmlnode *message, X2Out *o)
{
	PurpleAccount *account = purple_connection_get_account(js->gc);
	const char *to = xmlnode_get_attrib(message, "to");
	char *body, *oob, *url;
	Job *job;
	JabberID *jid;

	if (o->groupchat && o->has_body && o->id != NULL) {
		/* our room messages come back with this id: remember it, so the
		 * copy in a later archive page is known as ours */
		ImgState *st = img_state(js);
		char *key = g_strconcat("id:", o->id, NULL);

		if (st != NULL)
			own_remember(st, key);
		g_free(key);
	}
	if (o->groupchat || !o->has_body || to == NULL ||
	    !purple_account_get_bool(account, X2_IMG_OPT_CONTACTS, TRUE))
		return;

	body = child_text(message, "body", NULL);
	oob = oob_url_of(message);
	url = x2_img_candidate(body, oob, purple_account_get_bool(account,
		X2_UPLOAD_OPT_PLAIN_HTTP, FALSE), local_ok());
	g_free(body);
	g_free(oob);
	if (url == NULL)
		return;

	jid = jabber_id_new(to);
	if (jid == NULL) {
		g_free(url);
		return;
	}
	job = g_new0(Job, 1);
	job->js = js;
	job->kind = JOB_IM_OUT;
	job->url = url;
	job->conv_name = jabber_id_get_bare_jid(jid);
	job->alt_name = g_strdup(to);
	job->who = g_strdup(purple_account_get_username(account));
	job->ts = time(NULL);
	jabber_id_free(jid);
	enqueue(js, job);
}

/* ---- module plumbing ---- */

static void
inlineimg_account_options(GList **opts)
{
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Show images from links inline (contacts)"),
		X2_IMG_OPT_CONTACTS, TRUE));
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Show images from links inline (rooms)"),
		X2_IMG_OPT_ROOMS, FALSE));
	*opts = g_list_append(*opts, purple_account_option_int_new(
		_("Limit inline images to this size (KiB)"), X2_IMG_OPT_MAX_KIB,
		X2_IMG_DEFAULT_MAX_KIB));
}

static void
inlineimg_stream_new(JabberStream *js)
{
	ImgState *st = g_new0(ImgState, 1);

	g_queue_init(&st->pending);
	g_queue_init(&st->own);
	x2_ext_set_priv(js, &x2_ext_inlineimg, st);
}

/* Fetches hold sockets and timers: end them while the account still exists. */
static void
inlineimg_stream_closing(JabberStream *js)
{
	ImgState *st = img_state(js);
	GList *l;

	if (st == NULL)
		return;
	for (l = st->active; l != NULL; l = l->next) {
		Job *job = l->data;

		x2_http_get_cancel(job->get);
		job_free(job);
	}
	g_list_free(st->active);
	st->active = NULL;
	while (!g_queue_is_empty(&st->pending))
		job_free(g_queue_pop_head(&st->pending));
}

static void
inlineimg_stream_free(JabberStream *js)
{
	ImgState *st = img_state(js);

	if (st == NULL)
		return;
	if (st->active != NULL || !g_queue_is_empty(&st->pending))
		g_critical("xmpp2: inline image fetches alive at stream_free");
	while (!g_queue_is_empty(&st->own))
		g_free(g_queue_pop_head(&st->own));
	g_free(st);
	x2_ext_set_priv(js, &x2_ext_inlineimg, NULL);
}

const X2Ext x2_ext_inlineimg = {
	.name = "inlineimg",
	.account_options = inlineimg_account_options,
	.stream_new = inlineimg_stream_new,
	.stream_free = inlineimg_stream_free,
	.stream_closing = inlineimg_stream_closing,
	.inbound = inlineimg_inbound,
	.outbound = inlineimg_outbound,
};
