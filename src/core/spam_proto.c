/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file spam_proto.c XEP-0377 block-with-report builder
 */
#include "spam_proto.h"
#include "sid.h"

xmlnode *
x2_spam_block_new(const char *jid, gboolean report, const char *archive,
                  const char *stanza_id)
{
	xmlnode *block, *item, *rep, *sid;

	if (jid == NULL || *jid == '\0')
		return NULL;

	block = xmlnode_new("block");
	xmlnode_set_namespace(block, X2_NS_BLOCKING);
	item = xmlnode_new_child(block, "item");
	xmlnode_set_attrib(item, "jid", jid);
	if (!report)
		return block;

	rep = xmlnode_new_child(item, "report");
	xmlnode_set_namespace(rep, X2_NS_REPORTING);
	xmlnode_set_attrib(rep, "reason", X2_REPORT_SPAM);
	if (archive != NULL && *archive != '\0' &&
	    stanza_id != NULL && *stanza_id != '\0') {
		sid = xmlnode_new_child(rep, "stanza-id");
		xmlnode_set_namespace(sid, X2_NS_SID);
		xmlnode_set_attrib(sid, "by", archive);
		xmlnode_set_attrib(sid, "id", stanza_id);
	}
	return block;
}

gboolean
x2_spam_target_ok(const char *bare, const char *own_bare,
                  const char *const *refused)
{
	guint i;

	if (bare == NULL || *bare == '\0')
		return FALSE;
	if (own_bare != NULL && g_ascii_strcasecmp(bare, own_bare) == 0)
		return FALSE;
	for (i = 0; refused != NULL && refused[i] != NULL; i++)
		if (g_ascii_strcasecmp(bare, refused[i]) == 0)
			return FALSE;
	return TRUE;
}
