/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file selfping.c XEP-0410 MUC Self-Ping decisions (pure logic)
 */
#include <string.h>

#include "selfping.h"
#include "jid.h"

#define NS_STANZAS "urn:ietf:params:xml:ns:xmpp-stanzas"

/* The domain part of a JID: a pointer into it, not terminated */
static const char *
domain_of(const char *jid, gsize *len)
{
	const char *at = strchr(jid, '@');
	const char *slash = strchr(jid, '/');
	const char *start = jid;
	const char *end = jid + strlen(jid);

	if (slash != NULL)
		end = slash;
	if (at != NULL && (slash == NULL || at < slash))
		start = at + 1;
	*len = (gsize)(end - start);
	return start;
}

static gboolean
same_occupant(const char *occupant, const char *from)
{
	const char *r1 = strchr(occupant, '/');
	const char *r2 = strchr(from, '/');

	/* the nick is case sensitive, the room is not */
	return r1 != NULL && r2 != NULL && g_strcmp0(r1, r2) == 0 &&
	       x2_jid_same_bare(occupant, from);
}

static gboolean
same_room_or_service(const char *occupant, const char *from)
{
	const char *d1, *d2;
	gsize l1, l2;

	if (strchr(from, '/') == NULL && x2_jid_same_bare(occupant, from))
		return TRUE;
	/* the service answers for the room it hosts: a bare domain */
	if (strchr(from, '@') != NULL || strchr(from, '/') != NULL)
		return FALSE;
	d1 = domain_of(occupant, &l1);
	d2 = domain_of(from, &l2);
	return l1 == l2 && g_ascii_strncasecmp(d1, d2, l1) == 0;
}

X2SelfpingVerdict
x2_selfping_classify(const char *occupant, const char *from,
                     gboolean is_error, const char *condition)
{
	g_return_val_if_fail(occupant != NULL, X2_SELFPING_IGNORE);

	if (from == NULL)
		return X2_SELFPING_IGNORE;

	if (same_occupant(occupant, from)) {
		if (!is_error)
			return X2_SELFPING_JOINED;
		if (g_strcmp0(condition, "service-unavailable") == 0 ||
		    g_strcmp0(condition, "feature-not-implemented") == 0)
			return X2_SELFPING_JOINED;
		if (g_strcmp0(condition, "not-acceptable") == 0 ||
		    g_strcmp0(condition, "item-not-found") == 0)
			return X2_SELFPING_LOST;
		return X2_SELFPING_RETRY;
	}

	/* another entity answered: only an error from the room itself or
	 * its service says that we are not in */
	if (is_error && same_room_or_service(occupant, from))
		return X2_SELFPING_LOST;
	return X2_SELFPING_IGNORE;
}

char *
x2_selfping_error_condition(const xmlnode *iq)
{
	xmlnode *error, *c;

	g_return_val_if_fail(iq != NULL, NULL);

	error = xmlnode_get_child(iq, "error");
	if (error == NULL)
		return NULL;
	for (c = error->child; c != NULL; c = c->next) {
		if (c->type != XMLNODE_TYPE_TAG)
			continue;
		if (g_strcmp0(xmlnode_get_namespace(c), NS_STANZAS) == 0 &&
		    g_strcmp0(c->name, "text") != 0)
			return g_strdup(c->name);
	}
	return NULL;
}

gboolean
x2_selfping_due(gint64 now, gint64 seen, gint64 pinged, gint64 interval)
{
	gint64 last = MAX(seen, pinged);

	return now - last >= interval;
}
