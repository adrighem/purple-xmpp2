/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file styling.c XEP-0393 Message Styling, receiving side, see styling.h
 *
 * Blocks (render_lines) come first: a line starting with ``` opens a
 * preformatted block that ends at a line of exactly ```, or at the end of
 * the parent block; a run of lines starting with ">" is a quotation whose
 * content (one ">" and one leading blank removed) is parsed as blocks again.
 * Every other line is plain text with spans (parse_spans).  Each output line
 * is balanced HTML on its own, so blocks nest without bookkeeping.
 */
#include "styling.h"

#include <string.h>

#define QUOTE_OPEN "<font color=\"#808080\">"
#define QUOTE_CLOSE "</font>"
#define MONO_OPEN "<font face=\"monospace\">"
#define MONO_CLOSE "</font>"

/* ---- characters ---- */

static gboolean
is_ws(gunichar c)
{
	return g_unichar_isspace(c) || c == 0x85;
}

static gboolean
is_dir(char c)
{
	return c == '*' || c == '_' || c == '~' || c == '`';
}

static guint
dir_bit(char c)
{
	switch (c) {
	case '*':
		return 1;
	case '_':
		return 2;
	case '~':
		return 4;
	default:
		return 8;
	}
}

static gsize
dir_index(char c)
{
	switch (c) {
	case '*':
		return 0;
	case '_':
		return 1;
	case '~':
		return 2;
	default:
		return 3;
	}
}

static const char *
dir_open_tag(char c)
{
	switch (c) {
	case '*':
		return "<b>";
	case '_':
		return "<i>";
	case '~':
		return "<s>";
	default:
		return MONO_OPEN;
	}
}

static const char *
dir_close_tag(char c)
{
	switch (c) {
	case '*':
		return "</b>";
	case '_':
		return "</i>";
	case '~':
		return "</s>";
	default:
		return MONO_CLOSE;
	}
}

/* Is the character at byte @a i (i < len) white space? */
static gboolean
ws_at(const char *s, gsize i)
{
	return is_ws(g_utf8_get_char(s + i));
}

/* The character before byte @a i (i > 0); its first byte goes to *start */
static gunichar
prev_char(const char *s, gsize i, gsize *start)
{
	const char *p = g_utf8_find_prev_char(s, s + i);

	*start = (gsize)(p - s);
	return g_utf8_get_char(p);
}

/* ---- HTML out ---- */

/* Appends s[0..len) with &, <, > and " escaped; nothing else is markup */
static void
put_escaped(GString *out, const char *s, gsize len)
{
	gsize i;

	for (i = 0; i < len; i++) {
		switch (s[i]) {
		case '&':
			g_string_append(out, "&amp;");
			break;
		case '<':
			g_string_append(out, "&lt;");
			break;
		case '>':
			g_string_append(out, "&gt;");
			break;
		case '"':
			g_string_append(out, "&quot;");
			break;
		default:
			g_string_append_c(out, s[i]);
		}
	}
}

/* ---- spans ---- */

/* Longest chain of opening directives looked back over: one per kind but the
 * one that opens, so a longer chain cannot be a legitimate nesting. */
#define OPENER_CHAIN_MAX 3

/*
 * May a span start at byte @a i with directive @a c?  At the beginning of the
 * text, after white space, or after opening directives of other kinds only
 * (the chain "*_" before a "~", at most OPENER_CHAIN_MAX of them).  The walk
 * back is bounded: it runs at every position, so an unbounded one makes a
 * long "*_*_*_" body quadratic.
 */
static gboolean
opener_ok(const char *s, gsize i, char c)
{
	gsize k = i;
	guint steps;

	for (steps = 0; steps <= OPENER_CHAIN_MAX; steps++) {
		gunichar p;
		gsize start;

		if (k == 0)
			return TRUE;
		p = prev_char(s, k, &start);
		if (is_ws(p))
			return TRUE;
		if (p < 0x80 && is_dir((char)p) && (char)p != c) {
			k = start;
			continue;
		}
		return FALSE;
	}
	return FALSE;
}

/* Does a URL-like token start at byte @a i, at a token start? */
static gboolean
url_at(const char *s, gsize len, gsize i)
{
	static const char *const named[] = { "xmpp:", "mailto:", "tel:", "sip:",
	                                     "sips:", NULL };
	gsize n = 0, k;

	/* cheap test first: every scheme starts with a letter, and url_at() runs
	 * at every position of the text */
	if (!g_ascii_isalpha(s[i]) || !opener_ok(s, i, '\0'))
		return FALSE;
	for (k = 0; named[k] != NULL; k++)
		if (len - i >= strlen(named[k]) &&
		    g_ascii_strncasecmp(s + i, named[k], strlen(named[k])) == 0)
			return TRUE;
	/* scheme "://": a letter, then letters, digits, + - . */
	while (i + n < len && n < 16 &&
	       (g_ascii_isalnum(s[i + n]) || s[i + n] == '+' || s[i + n] == '-' ||
	        s[i + n] == '.'))
		n++;
	return n >= 2 && i + n + 2 < len && s[i + n] == ':' &&
	       s[i + n + 1] == '/' && s[i + n + 2] == '/';
}

/* End of the token that starts at @a i (first white space, or len) */
static gsize
token_end(const char *s, gsize len, gsize i)
{
	while (i < len && !ws_at(s, i))
		i = (gsize)(g_utf8_next_char(s + i) - s);
	return i;
}

/*
 * The closing directive for the span that opens at @a i with @a c: the first
 * @a c after the opening one that is not preceded by white space, with some
 * text in between.  Preformatted spans inside are skipped (their content is
 * not styling), and so are links, except that a link may end in the closing
 * directive ("_see https://example.org/x_").  Returns len if there is none.
 *
 * @a noclose[] (per kind) remembers kinds for which a search already failed:
 * a later opener of that kind cannot find a closer either, which keeps the
 * work linear for text full of openers that never close.
 */
static gsize
find_closer(const char *s, gsize len, gsize i, char c, gboolean *noclose)
{
	gsize p = i + 1;

	while (p < len) {
		if (s[p] == c) {
			gsize start;

			if (p > i + 1 && !is_ws(prev_char(s, p, &start)))
				return p;
			p++;
			continue;
		}
		if (c != '`' && s[p] == '`' && !noclose[dir_index('`')] &&
		    opener_ok(s, p, '`') && p + 1 < len && s[p + 1] != '`' &&
		    !ws_at(s, p + 1)) {
			gsize q = find_closer(s, len, p, '`', noclose);

			if (q < len) {
				p = q + 1;
				continue;
			}
			noclose[dir_index('`')] = TRUE;
		}
		if (url_at(s, len, p)) {
			gsize e = token_end(s, len, p);

			/* a closing directive may end the link */
			if (e > p + 1 && s[e - 1] == c && e - 1 > i + 1) {
				p = e - 1;
				continue;
			}
			p = e;
			continue;
		}
		p++;
	}
	return len;
}

/* Appends one UTF-8 character of s at byte @a i, returns the next index */
static gsize
put_char(GString *out, const char *s, gsize i)
{
	gsize next = (gsize)(g_utf8_next_char(s + i) - s);

	put_escaped(out, s + i, next - i);
	return next;
}

/* Text of one line (or of the inside of a span) to HTML with spans.
 * @a forbid: kinds of spans that must not start here, because one of
 * them is open around us. */
static void
parse_spans(const char *s, gsize len, guint forbid, GString *out,
            gboolean *styled)
{
	gboolean noclose[4] = { FALSE, FALSE, FALSE, FALSE };
	gsize i = 0;

	while (i < len) {
		char c = s[i];

		if (url_at(s, len, i)) {
			gsize e = token_end(s, len, i);

			put_escaped(out, s + i, e - i);
			i = e;
			continue;
		}
		if (is_dir(c) && !(forbid & dir_bit(c)) && !noclose[dir_index(c)] &&
		    i + 1 < len && s[i + 1] != c && !ws_at(s, i + 1) &&
		    opener_ok(s, i, c)) {
			gsize j = find_closer(s, len, i, c, noclose);

			if (j < len) {
				g_string_append(out, dir_open_tag(c));
				g_string_append_c(out, c);
				if (c == '`')
					put_escaped(out, s + i + 1, j - i - 1);
				else
					parse_spans(s + i + 1, j - i - 1, forbid | dir_bit(c),
					            out, styled);
				g_string_append_c(out, c);
				g_string_append(out, dir_close_tag(c));
				*styled = TRUE;
				i = j + 1;
				continue;
			}
			noclose[dir_index(c)] = TRUE;
		}
		i = put_char(out, s, i);
	}
}

/* ---- blocks ---- */

static void
emit(GPtrArray *out, GString *line)
{
	g_ptr_array_add(out, g_string_free(line, FALSE));
}

static void
emit_mono(GPtrArray *out, const char *line)
{
	GString *g = g_string_new(MONO_OPEN);

	put_escaped(g, line, strlen(line));
	g_string_append(g, MONO_CLOSE);
	emit(out, g);
}

/* Parses lines[0..n) as blocks; appends one balanced HTML line per input line */
static void
render_lines(char **lines, guint n, guint depth, GPtrArray *out,
             gboolean *styled)
{
	guint i = 0;

	while (i < n) {
		const char *line = lines[i];

		if (g_str_has_prefix(line, "```")) {
			*styled = TRUE;
			emit_mono(out, line);
			for (i++; i < n; i++) {
				gboolean closing = strcmp(lines[i], "```") == 0;

				emit_mono(out, lines[i]);
				if (closing) {
					i++;
					break;
				}
			}
		} else if (line[0] == '>' && depth < X2_STYLING_MAX_DEPTH) {
			guint j = i, k;
			char **inner;
			GPtrArray *sub = g_ptr_array_new_with_free_func(g_free);

			while (j < n && lines[j][0] == '>')
				j++;
			inner = g_new0(char *, j - i + 1);
			for (k = i; k < j; k++) {
				const char *t = lines[k] + 1;

				/* the first white space character after ">" is not text */
				if (*t == ' ' || *t == '\t')
					t++;
				inner[k - i] = g_strdup(t);
			}
			render_lines(inner, j - i, depth + 1, sub, styled);
			for (k = 0; k < sub->len; k++) {
				GString *g = g_string_new(QUOTE_OPEN "&gt; ");

				g_string_append(g, g_ptr_array_index(sub, k));
				g_string_append(g, QUOTE_CLOSE);
				emit(out, g);
			}
			g_strfreev(inner);
			g_ptr_array_free(sub, TRUE);
			*styled = TRUE;
			i = j;
		} else {
			GString *g = g_string_new(NULL);

			parse_spans(line, strlen(line), 0, g, styled);
			emit(out, g);
			i++;
		}
	}
}

char *
x2_styling_render(const char *body)
{
	GPtrArray *out;
	char **lines;
	GString *html;
	gboolean styled = FALSE;
	guint i, n;

	if (body == NULL || *body == '\0' || strlen(body) > X2_STYLING_MAX_BODY ||
	    !g_utf8_validate(body, -1, NULL))
		return NULL;

	lines = g_strsplit(body, "\n", -1);
	n = g_strv_length(lines);
	for (i = 0; i < n; i++) {
		gsize l = strlen(lines[i]);

		/* CRLF and lone CR line ends */
		while (l > 0 && lines[i][l - 1] == '\r')
			lines[i][--l] = '\0';
	}
	out = g_ptr_array_new_with_free_func(g_free);
	render_lines(lines, n, 0, out, &styled);
	g_strfreev(lines);

	if (!styled) {
		g_ptr_array_free(out, TRUE);
		return NULL;
	}
	html = g_string_new(NULL);
	for (i = 0; i < out->len; i++) {
		if (i > 0)
			g_string_append(html, "<br>");
		g_string_append(html, g_ptr_array_index(out, i));
	}
	g_ptr_array_free(out, TRUE);
	return g_string_free(html, FALSE);
}
