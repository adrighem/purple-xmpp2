/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file reactlog.c The reaction set of each sender per message (XEP-0444)
 */
#include "reactlog.h"

typedef struct {
	gint64 ts;
	char *set;
} Entry;

struct _X2ReactLog {
	guint capacity;
	GHashTable *entries;   /* "peer\ntarget\nsender" -> Entry */
	GQueue order;          /* the keys, oldest at the head */
};

static void
entry_free(gpointer p)
{
	Entry *e = p;

	g_free(e->set);
	g_free(e);
}

X2ReactLog *
x2_reactlog_new(guint capacity)
{
	X2ReactLog *log;

	g_return_val_if_fail(capacity > 0, NULL);

	log = g_new0(X2ReactLog, 1);
	log->capacity = capacity;
	log->entries = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     entry_free);
	g_queue_init(&log->order);
	return log;
}

void
x2_reactlog_free(X2ReactLog *log)
{
	if (log == NULL)
		return;
	/* the queue holds the keys of the table, which frees them */
	g_hash_table_destroy(log->entries);
	g_queue_clear(&log->order);
	g_free(log);
}

X2ReactVerdict
x2_reactlog_update(X2ReactLog *log, const char *peer, const char *target,
                   const char *sender, gint64 ts, const char *set)
{
	char *key;
	Entry *e;

	g_return_val_if_fail(log != NULL, X2_REACT_STALE);
	g_return_val_if_fail(peer != NULL && target != NULL && sender != NULL &&
	                     set != NULL, X2_REACT_STALE);

	key = g_strjoin("\n", peer, target, sender, NULL);
	e = g_hash_table_lookup(log->entries, key);
	if (e != NULL) {
		X2ReactVerdict v;

		if (ts < e->ts) {
			v = X2_REACT_STALE;
		} else if (g_str_equal(e->set, set)) {
			e->ts = ts;
			v = X2_REACT_SAME;
		} else {
			g_free(e->set);
			e->set = g_strdup(set);
			e->ts = ts;
			v = X2_REACT_NEW;
		}
		g_free(key);
		return v;
	}

	if (g_hash_table_size(log->entries) >= log->capacity) {
		char *oldest = g_queue_pop_head(&log->order);

		g_hash_table_remove(log->entries, oldest);
	}
	e = g_new0(Entry, 1);
	e->ts = ts;
	e->set = g_strdup(set);
	g_hash_table_insert(log->entries, key, e);
	g_queue_push_tail(&log->order, key);
	return X2_REACT_NEW;
}
