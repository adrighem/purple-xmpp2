/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_parse.c Messages that refer to other messages: parse, build
 */
#include <string.h>

#include "fallback.h"
#include "msgref_parse.h"

/* ---- text helpers ---- */

static gboolean
is_bidi_override(gunichar c)
{
	return (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

char *
x2_msgref_snippet(const char *text, guint max_cp)
{
	GString *out;
	const char *p;
	guint n = 0;
	gboolean space = TRUE, cut = FALSE;

	g_return_val_if_fail(text != NULL, NULL);

	if (!g_utf8_validate(text, -1, NULL))
		return NULL;

	out = g_string_new(NULL);
	for (p = text; *p != '\0'; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);

		if (is_bidi_override(c))
			continue;
		if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
			/* leading white space is dropped, runs become one */
			if (space)
				continue;
			c = ' ';
			space = TRUE;
		} else {
			space = FALSE;
		}
		if (n >= max_cp) {
			cut = TRUE;
			break;
		}
		g_string_append_unichar(out, c);
		n++;
	}
	while (out->len > 0 && out->str[out->len - 1] == ' ')
		g_string_truncate(out, out->len - 1);
	if (out->len == 0) {
		g_string_free(out, TRUE);
		return NULL;
	}
	if (cut)
		g_string_append(out, "\xE2\x80\xA6");
	return g_string_free(out, FALSE);
}

char *
x2_msgref_clean_name(const char *name)
{
	return name != NULL ? x2_msgref_snippet(name, X2_MSGREF_NAME_CP) : NULL;
}

/* ---- XEP-0444 reactions ---- */

gboolean
x2_reaction_valid(const char *s)
{
	gsize len;

	if (s == NULL || *s == '\0')
		return FALSE;
	len = strlen(s);
	if (len > 64 || !g_utf8_validate(s, len, NULL))
		return FALSE;
	for (; *s != '\0'; s = g_utf8_next_char(s)) {
		gunichar c = g_utf8_get_char(s);

		if (g_unichar_isspace(c) || g_unichar_iscntrl(c) ||
		    is_bidi_override(c) || (c < 0x80 && g_ascii_isalpha((gchar)c)))
			return FALSE;
	}
	return TRUE;
}

static gboolean
id_valid(const char *id)
{
	return id != NULL && *id != '\0' && strlen(id) <= X2_MSGREF_ID_MAX;
}

static gboolean
has_emoji(const GPtrArray *a, const char *s)
{
	guint i;

	for (i = 0; i < a->len; i++)
		if (g_str_equal(g_ptr_array_index(a, i), s))
			return TRUE;
	return FALSE;
}

gboolean
x2_reactions_parse(const xmlnode *message, X2Reactions *out)
{
	xmlnode *r, *c;
	const char *id;

	g_return_val_if_fail(message != NULL && out != NULL, FALSE);

	r = xmlnode_get_child_with_namespace(message, "reactions",
	                                     X2_NS_REACTIONS);
	id = r ? xmlnode_get_attrib(r, "id") : NULL;
	if (!id_valid(id))
		return FALSE;

	out->id = g_strdup(id);
	out->emojis = g_ptr_array_new_with_free_func(g_free);
	for (c = xmlnode_get_child(r, "reaction"); c != NULL;
	     c = xmlnode_get_next_twin(c)) {
		char *e = xmlnode_get_data(c);

		if (e != NULL && x2_reaction_valid(e) &&
		    !has_emoji(out->emojis, e) &&
		    out->emojis->len < X2_REACTIONS_MAX)
			g_ptr_array_add(out->emojis, e);
		else
			g_free(e);
	}
	return TRUE;
}

void
x2_reactions_clear(X2Reactions *r)
{
	if (r == NULL)
		return;
	g_free(r->id);
	r->id = NULL;
	if (r->emojis != NULL)
		g_ptr_array_free(r->emojis, TRUE);
	r->emojis = NULL;
}

static int
cmp_str(gconstpointer a, gconstpointer b)
{
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

char *
x2_reactions_canonical(const X2Reactions *r)
{
	GPtrArray *copy;
	GString *s = g_string_new(NULL);
	guint i;

	g_return_val_if_fail(r != NULL && r->emojis != NULL, NULL);

	copy = g_ptr_array_new();
	for (i = 0; i < r->emojis->len; i++)
		g_ptr_array_add(copy, g_ptr_array_index(r->emojis, i));
	g_ptr_array_sort(copy, cmp_str);
	for (i = 0; i < copy->len; i++) {
		if (i > 0)
			g_string_append_c(s, '\n');
		g_string_append(s, g_ptr_array_index(copy, i));
	}
	g_ptr_array_free(copy, TRUE);
	return g_string_free(s, FALSE);
}

xmlnode *
x2_reactions_new_message(const char *to, gboolean groupchat,
                         const char *target, const char *const *emojis)
{
	xmlnode *msg, *r, *c;
	guint n, i;

	g_return_val_if_fail(to != NULL && *to != '\0', NULL);
	g_return_val_if_fail(id_valid(target), NULL);

	for (n = 0; emojis != NULL && emojis[n] != NULL; n++)
		if (!x2_reaction_valid(emojis[n]) || n >= X2_REACTIONS_MAX)
			return NULL;

	msg = xmlnode_new("message");
	xmlnode_set_attrib(msg, "to", to);
	xmlnode_set_attrib(msg, "type", groupchat ? "groupchat" : "chat");
	r = xmlnode_new_child(msg, "reactions");
	xmlnode_set_namespace(r, X2_NS_REACTIONS);
	xmlnode_set_attrib(r, "id", target);
	for (i = 0; i < n; i++) {
		c = xmlnode_new_child(r, "reaction");
		xmlnode_insert_data(c, emojis[i], -1);
	}
	if (!groupchat) {
		/* archive it even where the server knows nothing of reactions */
		c = xmlnode_new_child(msg, "store");
		xmlnode_set_namespace(c, X2_NS_HINTS);
	}
	return msg;
}

/* ---- XEP-0424 retraction, XEP-0425 moderation ---- */

static char *
child_text(const xmlnode *parent, const char *name)
{
	xmlnode *c = parent ? xmlnode_get_child(parent, name) : NULL;
	char *t = c ? xmlnode_get_data(c) : NULL;

	if (t != NULL && *t == '\0') {
		g_free(t);
		t = NULL;
	}
	return t;
}

/* The reason sits in <moderated/>, in <retract/> or beside them */
static char *
find_reason(const xmlnode *a, const xmlnode *b, const xmlnode *c)
{
	char *r = child_text(a, "reason");

	if (r == NULL)
		r = child_text(b, "reason");
	if (r == NULL)
		r = child_text(c, "reason");
	return r;
}

gboolean
x2_retract_parse(const xmlnode *message, X2Retract *out)
{
	xmlnode *r, *mod, *fasten;
	const char *id, *by = NULL;
	gboolean moderated = FALSE;
	char *reason;

	g_return_val_if_fail(message != NULL && out != NULL, FALSE);

	r = xmlnode_get_child_with_namespace(message, "retract", X2_NS_RETRACT);
	if (r != NULL) {
		id = xmlnode_get_attrib(r, "id");
		mod = xmlnode_get_child_with_namespace(r, "moderated",
		                                       X2_NS_MODERATE);
		moderated = mod != NULL;
		by = mod ? xmlnode_get_attrib(mod, "by") : NULL;
		reason = find_reason(r, mod, NULL);
	} else {
		fasten = xmlnode_get_child_with_namespace(message, "apply-to",
		                                          X2_NS_FASTEN);
		if (fasten == NULL)
			return FALSE;
		id = xmlnode_get_attrib(fasten, "id");
		mod = xmlnode_get_child_with_namespace(fasten, "moderated",
		                                       X2_NS_MODERATE_0);
		r = xmlnode_get_child_with_namespace(mod ? mod : fasten,
		                                     "retract", X2_NS_RETRACT_0);
		if (r == NULL)
			return FALSE;
		moderated = mod != NULL;
		by = mod ? xmlnode_get_attrib(mod, "by") : NULL;
		reason = find_reason(mod, fasten, r);
	}
	if (!id_valid(id)) {
		g_free(reason);
		return FALSE;
	}

	out->id = g_strdup(id);
	out->reason = reason;
	out->moderated = moderated;
	out->by = (by != NULL && *by != '\0') ? g_strdup(by) : NULL;
	return TRUE;
}

void
x2_retract_clear(X2Retract *r)
{
	if (r == NULL)
		return;
	g_free(r->id);
	g_free(r->reason);
	g_free(r->by);
	memset(r, 0, sizeof(*r));
}

xmlnode *
x2_retract_new_message(const char *to, gboolean groupchat, const char *id)
{
	xmlnode *msg, *c;

	g_return_val_if_fail(to != NULL && *to != '\0', NULL);
	g_return_val_if_fail(id_valid(id), NULL);

	msg = xmlnode_new("message");
	xmlnode_set_attrib(msg, "to", to);
	xmlnode_set_attrib(msg, "type", groupchat ? "groupchat" : "chat");
	c = xmlnode_new_child(msg, "retract");
	xmlnode_set_namespace(c, X2_NS_RETRACT);
	xmlnode_set_attrib(c, "id", id);
	/* no children: the whole body is the fallback (XEP-0428) */
	c = xmlnode_new_child(msg, "fallback");
	xmlnode_set_namespace(c, X2_NS_FALLBACK);
	xmlnode_set_attrib(c, "for", X2_NS_RETRACT);
	c = xmlnode_new_child(msg, "body");
	xmlnode_insert_data(c, X2_RETRACT_FALLBACK_BODY, -1);
	if (!groupchat) {
		c = xmlnode_new_child(msg, "store");
		xmlnode_set_namespace(c, X2_NS_HINTS);
	}
	return msg;
}

/* ---- XEP-0461 replies ---- */

gboolean
x2_reply_parse(const xmlnode *message, X2Reply *out)
{
	xmlnode *r;
	const char *id, *to;

	g_return_val_if_fail(message != NULL && out != NULL, FALSE);

	r = xmlnode_get_child_with_namespace(message, "reply", X2_NS_REPLY);
	id = r ? xmlnode_get_attrib(r, "id") : NULL;
	if (!id_valid(id))
		return FALSE;
	to = xmlnode_get_attrib(r, "to");
	out->id = g_strdup(id);
	out->to = (to != NULL && *to != '\0') ? g_strdup(to) : NULL;
	return TRUE;
}

void
x2_reply_clear(X2Reply *r)
{
	if (r == NULL)
		return;
	g_free(r->id);
	g_free(r->to);
	memset(r, 0, sizeof(*r));
}

char *
x2_reply_unquote(const char *text)
{
	char **lines;
	GString *out;
	guint i, n;

	g_return_val_if_fail(text != NULL, NULL);

	if (!g_utf8_validate(text, -1, NULL))
		return NULL;

	lines = g_strsplit(text, "\n", -1);
	n = g_strv_length(lines);
	out = g_string_new(NULL);
	for (i = 0; i < n; i++) {
		const char *l = lines[i];

		while (*l == '>' || *l == ' ')
			l++;
		/* "Anna wrote:" introduces the quote, it is not the quote */
		if (i == 0 && n > 1 && g_str_has_suffix(l, ":") &&
		    lines[i + 1][0] != '\0')
			continue;
		if (out->len > 0)
			g_string_append_c(out, '\n');
		g_string_append(out, l);
	}
	g_strfreev(lines);
	return g_string_free(out, FALSE);
}

gboolean
x2_msgref_is_reference(const xmlnode *message)
{
	X2Reactions r;
	X2Retract t;

	g_return_val_if_fail(message != NULL, FALSE);

	if (x2_reactions_parse(message, &r)) {
		x2_reactions_clear(&r);
		return TRUE;
	}
	if (x2_retract_parse(message, &t)) {
		x2_retract_clear(&t);
		return TRUE;
	}
	return FALSE;
}
