/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks_priv.h State shared by bookmarks.c and bookmarks_net.c
 */
#ifndef XMPP2_EXT_BOOKMARKS_PRIV_H_
#define XMPP2_EXT_BOOKMARKS_PRIV_H_

#include <glib.h>
#include "xmlnode.h"

#include "core/bookmarks.h"
#include "jabber.h"

/* Seconds between two comparisons of the buddy list with `known` */
#define BM_POLL_SECS 30
/* Seconds a burst of blist signals waits before it is published */
#define BM_SETTLE_SECS 1
/* A session stops publishing after this many failed IQs */
#define BM_MAX_ERRORS 3

typedef enum {
	BM_MODE_UNKNOWN,
	BM_MODE_PEP,
	BM_MODE_LEGACY,
	BM_MODE_NONE
} BmMode;

typedef struct {
	JabberStream *js;
	BmMode mode;
	gboolean pep;          /* our account has a PEP service */
	gboolean compat;       /* the server converts between the two formats */
	gboolean started;      /* the first fetch was sent */
	gboolean synced;       /* the first fetch was applied */
	int applying;          /* our own blist changes: ignore the signals */
	GHashTable *known;     /* room JID -> X2Bookmark *, as on the server */
	GHashTable *pending;   /* iq id -> room JID of a publish */
	xmlnode *legacy;       /* XEP-0048 <storage/> as fetched */
	guint reconcile_timer;
	guint poll_timer;
	guint errors;
} BmState;

/** The state of a stream (NULL before stream_new), and its account. */
BmState *x2_bm_state(JabberStream *js);
PurpleAccount *x2_bm_account(BmState *st);

/** Sends the first fetch (PEP, or the private storage without PEP). */
void x2_bm_fetch(BmState *st);

/** Applies the first fetch to the buddy list; syncing starts after it. */
void x2_bm_initial_apply(BmState *st, GList *list);

/** Publishes @a bm (and remembers it as the server's state). */
void x2_bm_publish(BmState *st, X2Bookmark *bm);

/** Retracts the bookmark of @a jid. */
void x2_bm_retract(BmState *st, const char *jid);

#endif /* XMPP2_EXT_BOOKMARKS_PRIV_H_ */
