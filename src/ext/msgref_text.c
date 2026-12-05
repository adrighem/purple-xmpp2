/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msgref_text.c Texts of the notices of ext/msgref.c
 *
 * Everything that comes from a contact or a room (names, emoji, quotes,
 * reasons) is escaped here; the result is markup for a conversation.
 */
#include "xmpp2_internal.h"

#include "ext/msgref.h"

static char *
esc(const char *s)
{
	return g_markup_escape_text(s ? s : "", -1);
}

char *
x2_msgref_text_reaction(const char *who, gboolean self, const char *emojis,
                        const char *quote)
{
	char *w = esc(who), *e = esc(emojis), *q = esc(quote), *text;
	gboolean removed = emojis == NULL || *emojis == '\0';

	if (removed && quote != NULL)
		text = self ? g_strdup_printf(_("You removed your reactions to: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), q)
		            : g_strdup_printf(_("%s removed their reactions to: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), w, q);
	else if (removed)
		text = self ? g_strdup(_("You removed your reactions to a message"))
		            : g_strdup_printf(_("%s removed their reactions to a "
		                                "message"), w);
	else if (quote != NULL)
		text = self ? g_strdup_printf(_("You reacted %s to: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), e, q)
		            : g_strdup_printf(_("%s reacted %s to: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), w, e, q);
	else
		text = self ? g_strdup_printf(_("You reacted %s to a message"), e)
		            : g_strdup_printf(_("%s reacted %s to a message"), w, e);
	g_free(w);
	g_free(e);
	g_free(q);
	return text;
}
