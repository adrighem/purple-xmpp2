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

char *
x2_msgref_text_retract(const char *who, gboolean self, const char *quote)
{
	char *w = esc(who), *q = esc(quote), *text;

	if (quote != NULL)
		text = self ? g_strdup_printf(_("You retracted a message: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), q)
		            : g_strdup_printf(_("%s retracted a message: "
		                                "\xE2\x80\x9C%s\xE2\x80\x9D"), w, q);
	else
		text = self ? g_strdup(_("You retracted a message"))
		            : g_strdup_printf(_("%s retracted a message"), w);
	g_free(w);
	g_free(q);
	return text;
}

char *
x2_msgref_text_moderated(const char *author, const char *moderator,
                         const char *reason, const char *quote)
{
	char *a = esc(author), *m = esc(moderator);
	char *r = esc(reason), *q = esc(quote);
	GString *s = g_string_new(NULL);
	char *part;

	if (author != NULL && moderator != NULL)
		part = g_strdup_printf(_("Message from %s removed by moderator %s"),
		                       a, m);
	else if (author != NULL)
		part = g_strdup_printf(_("Message from %s removed by a moderator"),
		                       a);
	else if (moderator != NULL)
		part = g_strdup_printf(_("A message was removed by moderator %s"),
		                       m);
	else
		part = g_strdup(_("A message was removed by a moderator"));
	g_string_append(s, part);
	if (reason != NULL)
		g_string_append_printf(s, " (%s)", r);
	if (quote != NULL)
		g_string_append_printf(s, ": \xE2\x80\x9C%s\xE2\x80\x9D", q);
	g_free(part);
	g_free(a);
	g_free(m);
	g_free(r);
	g_free(q);
	return g_string_free(s, FALSE);
}

char *
x2_msgref_reply_marker(const char *who, const char *quote)
{
	/* no gettext: an arrow and the quoted text, like a mail client's */
	if (who != NULL)
		return g_strdup_printf("\xE2\x86\xAA %s: \xE2\x80\x9C%s\xE2\x80\x9D\n",
		                       who, quote);
	return g_strdup_printf("\xE2\x86\xAA \xE2\x80\x9C%s\xE2\x80\x9D\n",
	                       quote);
}
