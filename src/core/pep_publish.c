/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file pep_publish.c PEP <publish-options/> builder
 */
#include "pep_publish.h"

const char *const x2_pep_pairs_persistent[] = {
	"pubsub#persist_items", "true",
	"pubsub#max_items", "max",
	"pubsub#send_last_published_item", "never",
	"pubsub#access_model", "whitelist",
	NULL
};

static void
add_field(xmlnode *form, const char *var, const char *type, const char *value)
{
	xmlnode *field = xmlnode_new_child(form, "field");

	xmlnode_set_attrib(field, "var", var);
	if (type != NULL)
		xmlnode_set_attrib(field, "type", type);
	xmlnode_insert_data(xmlnode_new_child(field, "value"), value, -1);
}

xmlnode *
x2_pep_publish_options_new(const char *const *pairs)
{
	xmlnode *po = xmlnode_new("publish-options");
	xmlnode *form = xmlnode_new_child(po, "x");
	gsize i;

	xmlnode_set_namespace(form, "jabber:x:data");
	xmlnode_set_attrib(form, "type", "submit");
	add_field(form, "FORM_TYPE", "hidden", X2_NS_PUBSUB_PUBLISH_OPTIONS);
	for (i = 0; pairs != NULL && pairs[i] != NULL && pairs[i + 1] != NULL;
	     i += 2)
		add_field(form, pairs[i], NULL, pairs[i + 1]);
	return po;
}
