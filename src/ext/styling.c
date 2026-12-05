/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file styling.c XEP-0393 Message Styling: showing styled messages
 *
 * Receiving only.  The body_html hook (ext.h) is asked by message.c for the
 * HTML of a body, after the whole inbound chain has run: a correction has
 * already put its "corrected: " prefix into the text, so the styling sees
 * the text that is shown and never a marker that is not.  The parser is
 * core/styling.c; this file decides whether it applies:
 *
 * - not for error and headline messages;
 * - not for a message with <unstyled xmlns='urn:xmpp:styling:0'/> (the
 *   sender says the text only looks like styling);
 * - not for a message with an XHTML-IM <html/>: its formatting is shown and
 *   the plain body is only the fallback;
 * - not when the account option is off.
 *
 * When there is nothing to style the hook returns NULL and message.c escapes
 * the text as it always did.  What we send is unchanged: Pidgin's own
 * formatting goes out as XHTML-IM (message.c), never as styling directives.
 * The feature urn:xmpp:styling:0 is advertised (the XEP asks receivers to)
 * as long as the account option is on.
 */
#include "xmpp2_internal.h"

#include "accountopt.h"

#include "core/styling.h"
#include "ext/ext.h"
#include "jutil.h"
#include "namespaces.h"

#define X2_NS_STYLING "urn:xmpp:styling:0"

/* Account option: show XEP-0393 styling in received messages (default on) */
#define X2_STYLING_OPT "message_styling"

static gboolean
styling_enabled(JabberStream *js)
{
	return purple_account_get_bool(purple_connection_get_account(js->gc),
	                               X2_STYLING_OPT, TRUE);
}

/* Does the stream advertise styling?  Only while the option is on. */
static gboolean
styling_feature_enabled(JabberStream *js, const gchar *namespace)
{
	return styling_enabled(js);
}

static void
styling_plugin_init(PurplePlugin *plugin)
{
	jabber_add_feature(X2_NS_STYLING, styling_feature_enabled);
}

static void
styling_plugin_uninit(PurplePlugin *plugin)
{
	jabber_remove_feature(X2_NS_STYLING);
}

static void
styling_account_options(GList **opts)
{
	*opts = g_list_append(*opts, purple_account_option_bool_new(
		_("Show message styling in received messages"), X2_STYLING_OPT,
		TRUE));
}

static char *
styling_body_html(JabberStream *js, xmlnode *msg, const char *text)
{
	const char *type = xmlnode_get_attrib(msg, "type");

	if (text == NULL || !styling_enabled(js) ||
	    purple_strequal(type, "error") || purple_strequal(type, "headline"))
		return NULL;
	if (xmlnode_get_child_with_namespace(msg, "unstyled", X2_NS_STYLING) !=
	        NULL ||
	    xmlnode_get_child_with_namespace(msg, "html", NS_XHTML_IM) != NULL)
		return NULL;
	return x2_styling_render(text);
}

const X2Ext x2_ext_styling = {
	.name = "styling",
	.plugin_init = styling_plugin_init,
	.plugin_uninit = styling_plugin_uninit,
	.account_options = styling_account_options,
	.body_html = styling_body_html,
};
