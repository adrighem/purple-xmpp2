/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file fallback.c XEP-0428 Fallback Indication (pure logic)
 */
#include <string.h>

#include "fallback.h"

#define X2_NS_XHTML_IM "http://jabber.org/protocol/xhtml-im"

/* An unsigned decimal number; FALSE for empty, signs, junk and overflow */
static gboolean
parse_uint(const char *s, gsize *out)
{
	guint64 v = 0;

	if (s == NULL || *s == '\0')
		return FALSE;
	for (; *s != '\0'; s++) {
		if (*s < '0' || *s > '9' || v > G_MAXUINT32)
			return FALSE;
		v = v * 10 + (guint64)(*s - '0');
	}
	if (v > G_MAXUINT32)
		return FALSE;
	*out = (gsize)v;
	return TRUE;
}

/* Marks [start, end) of @a len code points; FALSE if the range is invalid */
static gboolean
mark_range(guint8 *marks, gsize len, const char *s_attr, const char *e_attr)
{
	gsize start = 0, end = len;

	if (s_attr != NULL && !parse_uint(s_attr, &start))
		return FALSE;
	if (e_attr != NULL && !parse_uint(e_attr, &end))
		return FALSE;
	if (start > end || end > len)
		return FALSE;
	memset(marks + start, 1, end - start);
	return TRUE;
}

static gboolean
is_fallback_for(const xmlnode *n, const char *for_ns)
{
	return n->type == XMLNODE_TYPE_TAG &&
	       g_strcmp0(n->name, "fallback") == 0 &&
	       g_strcmp0(xmlnode_get_namespace((xmlnode *)n), X2_NS_FALLBACK) == 0 &&
	       g_strcmp0(xmlnode_get_attrib((xmlnode *)n, "for"), for_ns) == 0;
}

/* Marks what one <fallback/> element covers; TRUE if it marked anything */
static gboolean
mark_element(xmlnode *fb, guint8 *marks, gsize len)
{
	xmlnode *b;
	gboolean any = FALSE, has_body = FALSE;

	for (b = xmlnode_get_child(fb, "body"); b != NULL;
	     b = xmlnode_get_next_twin(b)) {
		const char *s = xmlnode_get_attrib(b, "start");
		const char *e = xmlnode_get_attrib(b, "end");

		has_body = TRUE;
		if (s == NULL && e == NULL) {
			memset(marks, 1, len);
			any = TRUE;
		} else if (mark_range(marks, len, s, e)) {
			any = TRUE;
		}
	}
	if (!has_body && xmlnode_get_child(fb, "subject") == NULL) {
		/* no children: applies to every body and subject */
		memset(marks, 1, len);
		any = TRUE;
	}
	return any && len > 0;
}

char *
x2_fallback_cut(const char *text, gsize start, gsize end)
{
	const char *from, *to;
	gsize len;
	GString *out;

	g_return_val_if_fail(text != NULL, NULL);

	if (!g_utf8_validate(text, -1, NULL))
		return NULL;
	len = (gsize)g_utf8_strlen(text, -1);
	if (start > end || end > len)
		return NULL;
	from = g_utf8_offset_to_pointer(text, (glong)start);
	to = g_utf8_offset_to_pointer(text, (glong)end);
	out = g_string_new_len(text, from - text);
	g_string_append(out, to);
	return g_string_free(out, FALSE);
}

void
x2_fallback_set_body(xmlnode *message, const char *text)
{
	xmlnode *body, *html;
	char *ns;

	g_return_if_fail(message != NULL && text != NULL);

	body = xmlnode_get_child(message, "body");
	ns = g_strdup(body ? xmlnode_get_namespace(body) : NULL);
	if (body != NULL)
		xmlnode_free(body);
	body = xmlnode_new_child(message, "body");
	if (ns != NULL)
		xmlnode_set_namespace(body, ns);
	if (*text != '\0')
		xmlnode_insert_data(body, text, -1);
	g_free(ns);

	while ((html = xmlnode_get_child_with_namespace(message, "html",
	                                                X2_NS_XHTML_IM)) != NULL)
		xmlnode_free(html);
}

gboolean
x2_fallback_strip(xmlnode *message, const char *for_ns, char **removed)
{
	xmlnode *body, *c;
	char *text;
	guint8 *marks;
	GString *kept, *cut;
	const char *p;
	gsize len, i;
	gboolean any = FALSE;

	g_return_val_if_fail(message != NULL, FALSE);
	g_return_val_if_fail(for_ns != NULL, FALSE);

	body = xmlnode_get_child(message, "body");
	text = body ? xmlnode_get_data(body) : NULL;
	if (text == NULL || *text == '\0' || !g_utf8_validate(text, -1, NULL)) {
		g_free(text);
		return FALSE;
	}

	len = (gsize)g_utf8_strlen(text, -1);
	marks = g_malloc0(len);
	for (c = message->child; c != NULL; c = c->next)
		if (is_fallback_for(c, for_ns) && mark_element(c, marks, len))
			any = TRUE;
	if (!any) {
		g_free(marks);
		g_free(text);
		return FALSE;
	}

	kept = g_string_new(NULL);
	cut = g_string_new(NULL);
	for (p = text, i = 0; i < len; i++, p = g_utf8_next_char(p))
		g_string_append_len(marks[i] ? cut : kept, p,
		                    g_utf8_next_char(p) - p);

	x2_fallback_set_body(message, kept->str);

	if (removed != NULL)
		*removed = g_string_free(cut, FALSE);
	else
		g_string_free(cut, TRUE);
	g_string_free(kept, TRUE);
	g_free(marks);
	g_free(text);
	return TRUE;
}
