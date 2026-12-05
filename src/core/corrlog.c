/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file corrlog.c Who wrote which message id (XEP-0308 sender check)
 */
#include "corrlog.h"

#include <string.h>

struct _X2CorrLog {
	guint capacity;
	GHashTable *authors;   /* "peer\nid" -> sender */
	GQueue order;          /* the keys, oldest at the head */
	GHashTable *last_sent; /* peer -> id */
	GHashTable *infos;     /* "peer\nid" -> X2CorrInfo (owned strings) */
	GQueue info_order;     /* the keys of infos, oldest at the head */
};

static void
info_free(gpointer p)
{
	X2CorrInfo *i = p;

	g_free((char *)i->who);
	g_free((char *)i->text);
	g_free(i);
}

X2CorrLog *
x2_corrlog_new(guint capacity)
{
	X2CorrLog *log;

	g_return_val_if_fail(capacity > 0, NULL);

	log = g_new0(X2CorrLog, 1);
	log->capacity = capacity;
	log->authors = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                     g_free, g_free);
	log->last_sent = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                       g_free, g_free);
	g_queue_init(&log->order);
	log->infos = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                   info_free);
	g_queue_init(&log->info_order);
	return log;
}

void
x2_corrlog_free(X2CorrLog *log)
{
	if (log == NULL)
		return;
	/* the queue holds the keys of the table, which frees them */
	g_hash_table_destroy(log->authors);
	g_hash_table_destroy(log->last_sent);
	g_hash_table_destroy(log->infos);
	g_queue_clear(&log->order);
	g_queue_clear(&log->info_order);
	g_free(log);
}

/*
 * "peer\nid" for an id the sender chose, "\npeer\nid" for a stanza-id: a
 * peer is a JID and never starts with a line feed, so no id, whatever its
 * characters, can reach the other key space.
 */
static char *
make_key(const char *peer, const char *id, gboolean sid)
{
	if (strlen(id) > X2_CORRLOG_ID_MAX)
		return NULL;
	return sid ? g_strconcat("\n", peer, "\n", id, NULL)
	           : g_strconcat(peer, "\n", id, NULL);
}

static void
record(X2CorrLog *log, const char *peer, const char *id, gboolean sid,
       const char *sender)
{
	char *key;

	g_return_if_fail(log != NULL);
	g_return_if_fail(peer != NULL && id != NULL && sender != NULL);

	key = make_key(peer, id, sid);
	if (key == NULL)
		return;
	if (g_hash_table_contains(log->authors, key)) {
		/* same id again: the first author stands, a later forger
		 * cannot take over an id */
		g_free(key);
		return;
	}
	if (g_hash_table_size(log->authors) >= log->capacity) {
		char *oldest = g_queue_pop_head(&log->order);

		g_hash_table_remove(log->authors, oldest);
	}
	g_hash_table_insert(log->authors, key, g_strdup(sender));
	g_queue_push_tail(&log->order, key);
}

static X2CorrVerdict
check(const X2CorrLog *log, const char *peer, const char *id, gboolean sid,
      const char *sender)
{
	char *key;
	const char *author;

	g_return_val_if_fail(log != NULL, X2_CORR_UNKNOWN);
	g_return_val_if_fail(peer != NULL && id != NULL && sender != NULL,
	                     X2_CORR_UNKNOWN);

	key = make_key(peer, id, sid);
	if (key == NULL)
		return X2_CORR_UNKNOWN;
	author = g_hash_table_lookup(log->authors, key);
	g_free(key);
	if (author == NULL)
		return X2_CORR_UNKNOWN;
	return g_str_equal(author, sender) ? X2_CORR_OK : X2_CORR_MISMATCH;
}

static void
set_info(X2CorrLog *log, const char *peer, const char *id, gboolean sid,
         const char *who, const char *text)
{
	char *key;
	X2CorrInfo *info;

	g_return_if_fail(log != NULL);
	g_return_if_fail(peer != NULL && id != NULL);

	key = make_key(peer, id, sid);
	if (key == NULL)
		return;
	if (g_hash_table_contains(log->infos, key)) {
		g_free(key);
		return;
	}
	if (g_hash_table_size(log->infos) >= log->capacity) {
		char *oldest = g_queue_pop_head(&log->info_order);

		g_hash_table_remove(log->infos, oldest);
	}
	info = g_new0(X2CorrInfo, 1);
	info->who = g_strdup(who);
	info->text = g_strdup(text);
	g_hash_table_insert(log->infos, key, info);
	g_queue_push_tail(&log->info_order, key);
}

static gboolean
get_info(const X2CorrLog *log, const char *peer, const char *id, gboolean sid,
         X2CorrInfo *out)
{
	char *key;
	const X2CorrInfo *info;

	g_return_val_if_fail(log != NULL && out != NULL, FALSE);
	g_return_val_if_fail(peer != NULL && id != NULL, FALSE);

	key = make_key(peer, id, sid);
	if (key == NULL)
		return FALSE;
	info = g_hash_table_lookup(log->infos, key);
	g_free(key);
	if (info == NULL)
		return FALSE;
	*out = *info;
	return TRUE;
}

void
x2_corrlog_record(X2CorrLog *log, const char *peer, const char *id,
                  const char *sender)
{
	record(log, peer, id, FALSE, sender);
}

void
x2_corrlog_record_sid(X2CorrLog *log, const char *peer, const char *stanza_id,
                      const char *sender)
{
	record(log, peer, stanza_id, TRUE, sender);
}

X2CorrVerdict
x2_corrlog_check(const X2CorrLog *log, const char *peer, const char *id,
                 const char *sender)
{
	return check(log, peer, id, FALSE, sender);
}

X2CorrVerdict
x2_corrlog_check_ref(const X2CorrLog *log, const char *peer, gboolean room,
                     const char *id, const char *sender)
{
	X2CorrVerdict v = X2_CORR_UNKNOWN;

	if (!room)
		v = check(log, peer, id, FALSE, sender);
	if (v == X2_CORR_UNKNOWN)
		v = check(log, peer, id, TRUE, sender);
	return v;
}

void
x2_corrlog_set_info(X2CorrLog *log, const char *peer, const char *id,
                    const char *who, const char *text)
{
	set_info(log, peer, id, FALSE, who, text);
}

void
x2_corrlog_set_info_sid(X2CorrLog *log, const char *peer,
                        const char *stanza_id, const char *who,
                        const char *text)
{
	set_info(log, peer, stanza_id, TRUE, who, text);
}

gboolean
x2_corrlog_info(const X2CorrLog *log, const char *peer, const char *id,
                X2CorrInfo *out)
{
	return get_info(log, peer, id, FALSE, out);
}

gboolean
x2_corrlog_info_ref(const X2CorrLog *log, const char *peer, gboolean room,
                    const char *id, X2CorrInfo *out)
{
	gboolean found = FALSE;

	if (!room)
		found = get_info(log, peer, id, FALSE, out);
	if (!found)
		found = get_info(log, peer, id, TRUE, out);
	return found;
}
void
x2_corrlog_set_last_sent(X2CorrLog *log, const char *peer, const char *id)
{
	g_return_if_fail(log != NULL);
	g_return_if_fail(peer != NULL && id != NULL);

	/* one short string per conversation, but do not grow without bound */
	if (g_hash_table_size(log->last_sent) >= log->capacity)
		g_hash_table_remove_all(log->last_sent);
	g_hash_table_insert(log->last_sent, g_strdup(peer), g_strdup(id));
}

const char *
x2_corrlog_last_sent(const X2CorrLog *log, const char *peer)
{
	g_return_val_if_fail(log != NULL && peer != NULL, NULL);

	return g_hash_table_lookup(log->last_sent, peer);
}
