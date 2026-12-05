/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file mds_proto.c XEP-0490 publication builder
 */
#include "mds_proto.h"
#include "pep_publish.h"
#include "sid.h"

xmlnode *
x2_mds_publish_new(const char *conversation, const char *archive,
                   const char *stanza_id)
{
	xmlnode *pubsub, *publish, *item, *displayed, *sid;

	if (conversation == NULL || *conversation == '\0' ||
	    archive == NULL || *archive == '\0' ||
	    stanza_id == NULL || *stanza_id == '\0')
		return NULL;

	pubsub = xmlnode_new("pubsub");
	xmlnode_set_namespace(pubsub, X2_NS_PUBSUB);
	publish = xmlnode_new_child(pubsub, "publish");
	xmlnode_set_attrib(publish, "node", X2_NS_MDS_DISPLAYED);
	item = xmlnode_new_child(publish, "item");
	xmlnode_set_attrib(item, "id", conversation);
	displayed = xmlnode_new_child(item, "displayed");
	xmlnode_set_namespace(displayed, X2_NS_MDS_DISPLAYED);
	sid = xmlnode_new_child(displayed, "stanza-id");
	xmlnode_set_namespace(sid, X2_NS_SID);
	xmlnode_set_attrib(sid, "by", archive);
	xmlnode_set_attrib(sid, "id", stanza_id);

	xmlnode_insert_child(pubsub, x2_pep_publish_options_new(x2_pep_pairs_persistent));
	return pubsub;
}
