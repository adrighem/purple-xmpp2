/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file srvmerge.c XEP-0368 connection target order, see srvmerge.h
 */
#include "srvmerge.h"

#include <stdlib.h>
#include <string.h>

void
x2_srv_target_free(gpointer target)
{
	X2SrvTarget *t = target;

	if (t == NULL)
		return;
	g_free(t->host);
	g_free(t);
}

static gboolean
usable(const X2SrvTarget *t)
{
	return t->host != NULL && t->host[0] != '\0' &&
	       strcmp(t->host, ".") != 0 && t->port != 0;
}

static void
take(GPtrArray *out, const X2SrvTarget *t, gboolean direct_tls)
{
	X2SrvTarget *c = g_new0(X2SrvTarget, 1);

	c->host = g_strdup(t->host);
	c->port = t->port;
	c->priority = t->priority;
	c->weight = t->weight;
	c->direct_tls = direct_tls;
	g_ptr_array_add(out, c);
}

GPtrArray *
x2_srv_merge(const X2SrvTarget *tls, gsize n_tls,
             const X2SrvTarget *plain, gsize n_plain)
{
	GPtrArray *out = g_ptr_array_new_with_free_func(x2_srv_target_free);
	gsize i = 0, j = 0;

	g_return_val_if_fail(tls != NULL || n_tls == 0, out);
	g_return_val_if_fail(plain != NULL || n_plain == 0, out);

	for (;;) {
		while (i < n_tls && !usable(&tls[i]))
			i++;
		while (j < n_plain && !usable(&plain[j]))
			j++;
		if (i == n_tls && j == n_plain)
			break;
		/* Lower priority value first; direct TLS wins a tie. */
		if (j == n_plain ||
		    (i < n_tls && tls[i].priority <= plain[j].priority))
			take(out, &tls[i++], TRUE);
		else
			take(out, &plain[j++], FALSE);
	}
	return out;
}

/* Decimal 0..max, digits only. */
static gboolean
parse_u16(const char *s, guint max, guint16 *out)
{
	char *end = NULL;
	unsigned long v;

	if (s == NULL || !g_ascii_isdigit(s[0]))
		return FALSE;
	v = strtoul(s, &end, 10);
	if (*end != '\0' || v > max)
		return FALSE;
	*out = (guint16)v;
	return TRUE;
}

gboolean
x2_srv_parse_override(const char *spec, GArray *tls, GArray *plain)
{
	char **items;
	GArray *t_tls, *t_plain;
	gboolean ok = TRUE;
	guint k;

	g_return_val_if_fail(tls != NULL && plain != NULL, FALSE);
	if (spec == NULL || *spec == '\0')
		return FALSE;

	t_tls = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	t_plain = g_array_new(FALSE, TRUE, sizeof(X2SrvTarget));
	items = g_strsplit(spec, ",", -1);
	for (k = 0; ok && items[k] != NULL; k++) {
		char **f = g_strsplit(items[k], ":", -1);
		X2SrvTarget t = { 0 };

		ok = g_strv_length(f) == 5 && f[1][0] != '\0' &&
		     parse_u16(f[2], 65535, &t.port) && t.port != 0 &&
		     parse_u16(f[3], 65535, &t.priority) &&
		     parse_u16(f[4], 65535, &t.weight) &&
		     (strcmp(f[0], "tls") == 0 || strcmp(f[0], "tcp") == 0);
		if (ok) {
			t.direct_tls = strcmp(f[0], "tls") == 0;
			t.host = g_strdup(f[1]);
			g_array_append_val(t.direct_tls ? t_tls : t_plain, t);
		}
		g_strfreev(f);
	}
	g_strfreev(items);

	if (ok) {
		g_array_append_vals(tls, t_tls->data, t_tls->len);
		g_array_append_vals(plain, t_plain->data, t_plain->len);
	} else {
		for (k = 0; k < t_tls->len; k++)
			g_free(g_array_index(t_tls, X2SrvTarget, k).host);
		for (k = 0; k < t_plain->len; k++)
			g_free(g_array_index(t_plain, X2SrvTarget, k).host);
	}
	g_array_free(t_tls, TRUE);
	g_array_free(t_plain, TRUE);
	return ok;
}
