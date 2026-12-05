/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file mds_proto.c XEP-0490 publication builder
 */
#include "mds_proto.h"
#include "sid.h"

static void
add_field(xmlnode *form, const char *var, const char *type, const char *value)
{
	xmlnode *field = xmlnode_new_child(form, "field");
	xmlnode *v;

	xmlnode_set_attrib(field, "var", var);
	if (type != NULL)
		xmlnode_set_attrib(field, "type", type);
	v = xmlnode_new_child(field, "value");
	xmlnode_insert_data(v, value, -1);
}

xmlnode *
x2_mds_publish_new(const char *conversation, const char *archive,
                   const char *stanza_id)
{
	xmlnode *pubsub, *publish, *item, *displayed, *sid, *opts, *form;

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

	opts = xmlnode_new_child(pubsub, "publish-options");
	form = xmlnode_new_child(opts, "x");
	xmlnode_set_namespace(form, "jabber:x:data");
	xmlnode_set_attrib(form, "type", "submit");
	add_field(form, "FORM_TYPE", "hidden", X2_NS_PUBSUB_PUBLISH_OPTIONS);
	add_field(form, "pubsub#persist_items", NULL, "true");
	add_field(form, "pubsub#max_items", NULL, "max");
	add_field(form, "pubsub#send_last_published_item", NULL, "never");
	add_field(form, "pubsub#access_model", NULL, "whitelist");
	return pubsub;
}
