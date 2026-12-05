/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks.c Room bookmarks: XEP-0402 and XEP-0048 (pure logic)
 */
#include <string.h>

#include "bookmarks.h"

#define NS_DATA "jabber:x:data"
#define NS_PUBLISH_OPTIONS "http://jabber.org/protocol/pubsub#publish-options"

/* ---- text from the wire ---- */

/* Valid UTF-8 without control characters, trimmed and bounded; NULL if
 * nothing is left.  Newlines and tabs become blanks first. */
static char *
clean_text(const char *s)
{
	GString *out;
	const char *p;
	glong chars = 0;
	char *res;

	if (s == NULL || !g_utf8_validate(s, -1, NULL))
		return NULL;
	out = g_string_new(NULL);
	for (p = s; *p != '\0' && chars < X2_BOOKMARK_TEXT_MAX;
	     p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);

		if (c == '\n' || c == '\t' || c == '\r')
			c = ' ';
		else if (g_unichar_iscntrl(c))
			continue;
		g_string_append_unichar(out, c);
		chars++;
	}
	res = g_strstrip(g_string_free(out, FALSE));
	if (*res == '\0') {
		g_free(res);
		return NULL;
	}
	return res;
}

/* Passwords may contain anything printable, including edge blanks */
static char *
clean_password(const char *s)
{
	char *res;

	if (s == NULL || *s == '\0' || !g_utf8_validate(s, -1, NULL) ||
	    g_utf8_strlen(s, -1) > X2_BOOKMARK_TEXT_MAX)
		return NULL;
	res = g_strdup(s);
	for (char *p = res; *p != '\0'; p++)
		if ((guchar)*p < 0x20 || *p == 0x7f) {
			g_free(res);
			return NULL;
		}
	return res;
}

char *
x2_bookmark_normalize_jid(const char *jid)
{
	const char *at;
	const char *p;

	if (jid == NULL || *jid == '\0' || strlen(jid) > 1023 ||
	    !g_utf8_validate(jid, -1, NULL))
		return NULL;
	at = strchr(jid, '@');
	if (at == NULL || at == jid || at[1] == '\0' ||
	    strchr(at + 1, '@') != NULL || strchr(jid, '/') != NULL)
		return NULL;
	for (p = jid; *p != '\0'; p++)
		if ((guchar)*p <= 0x20 || *p == 0x7f)
			return NULL;
	return g_ascii_strdown(jid, -1);
}

/* ---- the record ---- */

X2Bookmark *
x2_bookmark_new(const char *jid)
{
	X2Bookmark *b = g_new0(X2Bookmark, 1);

	b->jid = g_strdup(jid);
	return b;
}

X2Bookmark *
x2_bookmark_dup(const X2Bookmark *b)
{
	X2Bookmark *d = x2_bookmark_new(b->jid);

	d->name = g_strdup(b->name);
	d->nick = g_strdup(b->nick);
	d->password = g_strdup(b->password);
	d->autojoin = b->autojoin;
	d->raw = b->raw ? xmlnode_copy(b->raw) : NULL;
	return d;
}

void
x2_bookmark_free(X2Bookmark *b)
{
	if (b == NULL)
		return;
	g_free(b->jid);
	g_free(b->name);
	g_free(b->nick);
	g_free(b->password);
	if (b->raw != NULL)
		xmlnode_free(b->raw);
	g_free(b);
}

void
x2_bookmarks_free(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)x2_bookmark_free);
}

static gboolean
same_text(const char *a, const char *b)
{
	return g_strcmp0(a != NULL ? a : "", b != NULL ? b : "") == 0;
}

gboolean
x2_bookmark_equal(const X2Bookmark *a, const X2Bookmark *b)
{
	return g_strcmp0(a->jid, b->jid) == 0 && a->autojoin == b->autojoin &&
	       same_text(a->name, b->name) && same_text(a->nick, b->nick) &&
	       same_text(a->password, b->password);
}

/* ---- parsing ---- */

static gboolean
attr_true(const char *v)
{
	return g_strcmp0(v, "true") == 0 || g_strcmp0(v, "1") == 0;
}

/* Name, autojoin, nick and password of a <conference/>, either format */
static void
fill_from_conference(X2Bookmark *b, const xmlnode *conf)
{
	char *data;
	xmlnode *c;

	b->name = clean_text(xmlnode_get_attrib(conf, "name"));
	b->autojoin = attr_true(xmlnode_get_attrib(conf, "autojoin"));
	c = xmlnode_get_child(conf, "nick");
	if (c != NULL) {
		data = xmlnode_get_data(c);
		b->nick = clean_text(data);
		g_free(data);
	}
	c = xmlnode_get_child(conf, "password");
	if (c != NULL) {
		data = xmlnode_get_data(c);
		b->password = clean_password(data);
		g_free(data);
	}
	b->raw = xmlnode_copy(conf);
}

static xmlnode *
first_tag(const xmlnode *parent)
{
	xmlnode *c;

	for (c = parent->child; c != NULL; c = c->next)
		if (c->type == XMLNODE_TYPE_TAG)
			return c;
	return NULL;
}

GList *
x2_bookmarks_parse_items(const xmlnode *items, GList **retracted)
{
	GList *out = NULL;
	guint n = 0;
	xmlnode *it;

	g_return_val_if_fail(items != NULL, NULL);
	if (retracted != NULL)
		*retracted = NULL;

	for (it = items->child; it != NULL; it = it->next) {
		char *jid;

		if (it->type != XMLNODE_TYPE_TAG || n >= X2_BOOKMARKS_MAX)
			continue;
		jid = x2_bookmark_normalize_jid(xmlnode_get_attrib(it, "id"));
		if (jid == NULL)
			continue;
		if (g_strcmp0(it->name, "retract") == 0 && retracted != NULL) {
			*retracted = g_list_prepend(*retracted, jid);
			n++;
		} else if (g_strcmp0(it->name, "item") == 0) {
			xmlnode *conf = xmlnode_get_child_with_namespace(it,
				"conference", X2_NS_BOOKMARKS);
			X2Bookmark *b;

			if (conf == NULL || first_tag(it) != conf) {
				g_free(jid);
				continue;
			}
			b = x2_bookmark_new(jid);
			fill_from_conference(b, conf);
			out = g_list_prepend(out, b);
			g_free(jid);
			n++;
		} else
			g_free(jid);
	}
	if (retracted != NULL)
		*retracted = g_list_reverse(*retracted);
	return g_list_reverse(out);
}

GList *
x2_bookmarks_parse_storage(const xmlnode *storage)
{
	GList *out = NULL;
	guint n = 0;
	xmlnode *c;

	g_return_val_if_fail(storage != NULL, NULL);

	for (c = storage->child; c != NULL && n < X2_BOOKMARKS_MAX;
	     c = c->next) {
		char *jid;
		X2Bookmark *b;

		if (c->type != XMLNODE_TYPE_TAG ||
		    g_strcmp0(c->name, "conference") != 0)
			continue;
		jid = x2_bookmark_normalize_jid(xmlnode_get_attrib(c, "jid"));
		if (jid == NULL)
			continue;
		b = x2_bookmark_new(jid);
		fill_from_conference(b, c);
		out = g_list_prepend(out, b);
		g_free(jid);
		n++;
	}
	return g_list_reverse(out);
}

/* ---- building ---- */

/* A <conference/> for @a b, with the children of the one it came from
 * that this module does not own (<extensions/>).  @a legacy adds the jid
 * attribute and the XEP-0048 namespace.  It is always built fresh: the
 * original may use namespace prefixes, which would hide the namespace
 * from the children added here. */
static xmlnode *
build_conference(const X2Bookmark *b, gboolean legacy)
{
	xmlnode *conf = xmlnode_new("conference");
	xmlnode *c;

	xmlnode_set_namespace(conf, legacy ? X2_NS_BOOKMARKS_LEGACY
	                                   : X2_NS_BOOKMARKS);
	if (legacy)
		xmlnode_set_attrib(conf, "jid", b->jid);
	if (b->name != NULL && *b->name != '\0')
		xmlnode_set_attrib(conf, "name", b->name);
	xmlnode_set_attrib(conf, "autojoin", b->autojoin ? "true" : "false");
	if (b->nick != NULL && *b->nick != '\0')
		xmlnode_insert_data(xmlnode_new_child(conf, "nick"), b->nick, -1);
	if (b->password != NULL && *b->password != '\0')
		xmlnode_insert_data(xmlnode_new_child(conf, "password"),
		                    b->password, -1);
	for (c = b->raw ? b->raw->child : NULL; c != NULL; c = c->next)
		if (c->type == XMLNODE_TYPE_TAG &&
		    g_strcmp0(c->name, "nick") != 0 &&
		    g_strcmp0(c->name, "password") != 0)
			xmlnode_insert_child(conf, xmlnode_copy(c));
	return conf;
}

xmlnode *
x2_bookmark_build_item(const X2Bookmark *b)
{
	xmlnode *item = xmlnode_new("item");

	xmlnode_set_attrib(item, "id", b->jid);
	xmlnode_insert_child(item, build_conference(b, FALSE));
	return item;
}

static void
add_field(xmlnode *x, const char *var, const char *type, const char *value)
{
	xmlnode *f = xmlnode_new_child(x, "field");

	xmlnode_set_attrib(f, "var", var);
	if (type != NULL)
		xmlnode_set_attrib(f, "type", type);
	xmlnode_insert_data(xmlnode_new_child(f, "value"), value, -1);
}

xmlnode *
x2_bookmark_publish_options(void)
{
	xmlnode *po = xmlnode_new("publish-options");
	xmlnode *x = xmlnode_new_child(po, "x");

	xmlnode_set_namespace(x, NS_DATA);
	xmlnode_set_attrib(x, "type", "submit");
	add_field(x, "FORM_TYPE", "hidden", NS_PUBLISH_OPTIONS);
	add_field(x, "pubsub#persist_items", NULL, "true");
	add_field(x, "pubsub#max_items", NULL, "max");
	add_field(x, "pubsub#send_last_published_item", NULL, "never");
	add_field(x, "pubsub#access_model", NULL, "whitelist");
	return po;
}

static xmlnode *
storage_find(const xmlnode *storage, const char *jid)
{
	xmlnode *c;

	for (c = storage->child; c != NULL; c = c->next) {
		char *cj;
		gboolean same;

		if (c->type != XMLNODE_TYPE_TAG ||
		    g_strcmp0(c->name, "conference") != 0)
			continue;
		cj = x2_bookmark_normalize_jid(xmlnode_get_attrib(c, "jid"));
		same = g_strcmp0(cj, jid) == 0;
		g_free(cj);
		if (same)
			return c;
	}
	return NULL;
}

void
x2_bookmark_storage_set(xmlnode *storage, const X2Bookmark *b)
{
	xmlnode *old = storage_find(storage, b->jid);
	X2Bookmark *with_raw = NULL;
	xmlnode *conf;

	if (old != NULL && b->raw == NULL) {
		/* keep what the other client stored beside our fields */
		with_raw = x2_bookmark_dup(b);
		with_raw->raw = xmlnode_copy(old);
		b = with_raw;
	}
	conf = build_conference(b, TRUE);
	if (old != NULL)
		xmlnode_free(old);
	xmlnode_insert_child(storage, conf);
	x2_bookmark_free(with_raw);
}

void
x2_bookmark_storage_remove(xmlnode *storage, const char *jid)
{
	xmlnode *old;

	while ((old = storage_find(storage, jid)) != NULL)
		xmlnode_free(old);
}
