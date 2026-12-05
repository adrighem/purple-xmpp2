/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file bookmarks.h Room bookmarks: XEP-0402 and XEP-0048 (pure logic)
 *
 * Parse and build the two bookmark formats and validate what the server
 * (or another of our devices) tells us.  Only <glib.h> and libpurple's
 * xmlnode.h are used, so this is unit tested without a connection.
 *
 * All text that comes from the wire is bounded and stripped of control
 * characters here; a bookmark that is not a plain room JID is dropped.
 */
#ifndef XMPP2_CORE_BOOKMARKS_H_
#define XMPP2_CORE_BOOKMARKS_H_

#include <glib.h>
#include "xmlnode.h"

#define X2_NS_BOOKMARKS "urn:xmpp:bookmarks:1"
#define X2_NS_BOOKMARKS_COMPAT "urn:xmpp:bookmarks:1#compat"
#define X2_NS_BOOKMARKS_LEGACY "storage:bookmarks"
#define X2_NS_PRIVATE "jabber:iq:private"

/* Bookmarks taken from one answer or storage; the rest is ignored */
#define X2_BOOKMARKS_MAX 500
/* Longest name, nick and password accepted, in characters */
#define X2_BOOKMARK_TEXT_MAX 256

typedef struct {
	char *jid;       /* room@service, lower case, never a resource */
	char *name;      /* human readable title, or NULL */
	char *nick;      /* nickname to join with, or NULL */
	char *password;  /* room password, or NULL */
	gboolean autojoin;
	xmlnode *raw;    /* the <conference/> it came from (extensions), or NULL */
} X2Bookmark;

/**
 * Checks a room JID from the wire: exactly node@domain, no resource, no
 * white space or control characters, at most 1023 bytes, valid UTF-8.
 *
 * @return The lower-cased JID (g_free), or NULL if it is not acceptable.
 */
char *x2_bookmark_normalize_jid(const char *jid);

/** A bookmark for @a jid (already normalized), all other fields empty. */
X2Bookmark *x2_bookmark_new(const char *jid);
X2Bookmark *x2_bookmark_dup(const X2Bookmark *b);
void x2_bookmark_free(X2Bookmark *b);

/** Same JID, name, nick, password and autojoin ("" and NULL are equal). */
gboolean x2_bookmark_equal(const X2Bookmark *a, const X2Bookmark *b);

/**
 * Limits the password of @a local, a bookmark made from a local chat, to
 * what the server already had: it becomes the password of @a known (the
 * server's bookmark of the same room, may be NULL) or none.  A bookmark is
 * stored in the clear and readable by the PEP access list, so a room password
 * typed here is never published; one that another client put on the server is
 * kept and not overwritten.
 */
void x2_bookmark_limit_password(X2Bookmark *local, const X2Bookmark *known);

/**
 * Bookmarks of an XEP-0402 <items node='urn:xmpp:bookmarks:1'/>, from a
 * query result or a notification.  The item id is the room JID.  Items
 * that are not conferences of that namespace or have a bad id are skipped.
 *
 * @param retracted  If not NULL, receives the (normalized) ids of
 *                   <retract/> children, a list of char *.
 * @return A list of X2Bookmark, at most X2_BOOKMARKS_MAX.
 */
GList *x2_bookmarks_parse_items(const xmlnode *items, GList **retracted);

/** Bookmarks of an XEP-0048 <storage xmlns='storage:bookmarks'/>. */
GList *x2_bookmarks_parse_storage(const xmlnode *storage);

/** Frees a list of X2Bookmark. */
void x2_bookmarks_free(GList *list);

/**
 * Builds <item id=JID><conference xmlns='urn:xmpp:bookmarks:1' .../></item>.
 * Children the module does not know (<extensions/>) are kept from
 * @a b->raw.
 */
xmlnode *x2_bookmark_build_item(const X2Bookmark *b);

/**
 * The <publish-options/> that XEP-0402 asks for: persist, max items,
 * whitelist access, no last item sent to new subscribers.
 */
xmlnode *x2_bookmark_publish_options(void);

/**
 * Inserts or replaces the <conference/> of @a b in an XEP-0048 storage,
 * keeping everything else (urls, conferences it does not own, unknown
 * children) as it was.
 */
void x2_bookmark_storage_set(xmlnode *storage, const X2Bookmark *b);

/** Removes the <conference/> of @a jid from an XEP-0048 storage. */
void x2_bookmark_storage_remove(xmlnode *storage, const char *jid);

#endif /* XMPP2_CORE_BOOKMARKS_H_ */
