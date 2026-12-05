/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/styling.c (XEP-0393): the examples of the XEP, nesting
 * rules, preformatted spans and blocks, quotations, links, Unicode, escaping
 * and hostile input. */
#include <string.h>
#include <glib.h>

#include "x2test.h"

#include "styling.h"

#define MONO(x) "<font face=\"monospace\">" x "</font>"
#define QUOTE(x) "<font color=\"#808080\">" x "</font>"
#define BR "<br>"

/* The body renders as @a html; NULL expects "nothing to style" */
static void
check(const char *body, const char *html)
{
	char *r = x2_styling_render(body);

	if (g_strcmp0(r, html) != 0)
		g_error("styling of [%s]\n  got      [%s]\n  expected [%s]", body,
		        r ? r : "(none)", html ? html : "(none)");
	g_free(r);
}

static void
test_spans(void)
{
	check("*bold*", "<b>*bold*</b>");
	check("_it_", "<i>_it_</i>");
	check("~gone~", "<s>~gone~</s>");
	check("`code`", MONO("`code`"));
	check("This is *bold* text", "This is <b>*bold*</b> text");
	check("Wow, I can write in `monospace`!",
	      "Wow, I can write in " MONO("`monospace`") "!");
	check("Everyone ~dis~likes cake.", "Everyone <s>~dis~</s>likes cake.");
	check("a *b* _c_ ~d~ `e`", "a <b>*b*</b> <i>_c_</i> <s>~d~</s> "
	      MONO("`e`"));
	check("\t*x*", "\t<b>*x*</b>");
	check("*multi word span*", "<b>*multi word span*</b>");
}

static void
test_xep_examples(void)
{
	/* section 6.2: styled */
	check("plain _emphasis_ plain", "plain <i>_emphasis_</i> plain");
	check("`pre` plain *strong*", MONO("`pre`") " plain <b>*strong*</b>");
	check("*strong*plain*", "<b>*strong*</b>plain*");
	check("* plain *strong*", "* plain <b>*strong*</b>");
	/* section 6.2: nothing styled */
	check("not strong*", NULL);
	check("*not strong", NULL);
	check("*not \n strong*", NULL);
	check("*not *strong", NULL);
	check("**", NULL);
	check("***", NULL);
	check("****", NULL);
	/* examples 8 and 2: spans do not escape their line */
	check("The full title is _Twelfth Night, or What You Will_ but\n_most_ "
	      "people shorten it.",
	      "The full title is <i>_Twelfth Night, or What You Will_</i> but" BR
	      "<i>_most_</i> people shorten it.");
	check("There are three blocks in this body, one per line,\n"
	      "but there is no *formatting\nas spans* may not escape blocks.", NULL);
	/* preformatted span examples */
	check("This is `monospace`", "This is " MONO("`monospace`"));
	check("This is `*monospace*`", "This is " MONO("`*monospace*`"));
	check("This is *`monospace and bold`*",
	      "This is <b>*" MONO("`monospace and bold`") "*</b>");
}

static void
test_plain_untouched(void)
{
	check(NULL, NULL);
	check("", NULL);
	check("hello", NULL);
	check("2 * 3 * 4", NULL);
	check("5*3*2", NULL);
	check("snake_case_name", NULL);
	check("a_b_c and x*y*z", NULL);
	check("price: 5 ~ 10", NULL);
	check("* just a bullet", NULL);
	check("a ~ b ~ c", NULL);
	check("`", NULL);
	check("``", NULL);
	check("`  `", NULL);
	check("`` x ``", NULL);
	check("a ```b```", NULL);
	check("_ _", NULL);
	check("* *", NULL);
	check("*\n*", NULL);
	check("___", NULL);
	check("~~x~~", NULL);
	check("**bold**", NULL);
}

static void
test_whitespace_rules(void)
{
	check("*x *", NULL);
	check("* x*", NULL);
	check("_ x_", NULL);
	check("~x ~", NULL);
	check("*x* *y *", "<b>*x*</b> *y *");
	/* opener only at the start, after white space or other openers */
	check("a*b*", NULL);
	check("a *b*", "a <b>*b*</b>");
	check("(*b*)", NULL);
	check("-_i_-", NULL);
	check("*_i_*", "<b>*<i>_i_</i>*</b>");
	/* Unicode white space counts: NBSP, NEL, ideographic space */
	check("*\xc2\xa0x*", NULL);
	check("*x\xc2\xa0*", NULL);
	check("*x\xc2\x85*", NULL);
	check("*x\xe3\x80\x80*", NULL);
	check("\xc2\xa0*x*", "\xc2\xa0<b>*x*</b>");
	check("\xe3\x80\x80_x_", "\xe3\x80\x80<i>_x_</i>");
}

static void
test_nesting(void)
{
	check("*_both_*", "<b>*<i>_both_</i>*</b>");
	check("_*both*_", "<i>_<b>*both*</b>_</i>");
	check("*bold _and italic_ done*", "<b>*bold <i>_and italic_</i> done*</b>");
	check("~*_x_*~", "<s>~<b>*<i>_x_</i>*</b>~</s>");
	check("*`c`*", "<b>*" MONO("`c`") "*</b>");
	/* the same directive is never nested in itself; matching is lazy */
	check("*a *b* c*", "<b>*a *b*</b> c*");
	check("_a _b_ c_", "<i>_a _b_</i> c_");
	/* a closer of another kind inside does not end the span */
	check("*a _b* c_", "<b>*a _b*</b> c_");
	check("*strong*plain*", "<b>*strong*</b>plain*");
	check("*a*b*c*", "<b>*a*</b>b*c*");
	check("_a_b_", "<i>_a_</i>b_");
}

static void
test_code_spans(void)
{
	check("`*not bold*`", MONO("`*not bold*`"));
	check("`_x_ ~y~ *z*`", MONO("`_x_ ~y~ *z*`"));
	check("`a *b* c` and *d*", MONO("`a *b* c`") " and <b>*d*</b>");
	/* a closing directive inside code does not close the outer span */
	check("*a `b*c` d*", "<b>*a " MONO("`b*c`") " d*</b>");
	check("_a `b_c` d_", "<i>_a " MONO("`b_c`") " d_</i>");
	/* an unclosed code opener does not hide the rest */
	check("`abc *x*", "`abc <b>*x*</b>");
	check("a `b` `c`", "a " MONO("`b`") " " MONO("`c`"));
	check("x ` y` *z*", "x ` y` <b>*z*</b>");
	/* html in code stays text */
	check("`<b>x</b>`", MONO("`&lt;b&gt;x&lt;/b&gt;`"));
}

static void
test_pre_blocks(void)
{
	check("```\n*x*\n```",
	      MONO("```") BR MONO("*x*") BR MONO("```"));
	check("```js\n_a_\nmore", MONO("```js") BR MONO("_a_") BR MONO("more"));
	check("```\na\n```\n*b*", MONO("```") BR MONO("a") BR MONO("```") BR
	      "<b>*b*</b>");
	check("```", MONO("```"));
	check("``` ignored\n_x_\n```", MONO("``` ignored") BR MONO("_x_") BR
	      MONO("```"));
	/* only a line of exactly three graves closes */
	check("```\na\n```x\n_b_\n```",
	      MONO("```") BR MONO("a") BR MONO("```x") BR MONO("_b_") BR
	      MONO("```"));
	check("```\n```\n_x_", MONO("```") BR MONO("```") BR "<i>_x_</i>");
	check("```\n> not a quote\n```",
	      MONO("```") BR MONO("&gt; not a quote") BR MONO("```"));
	check("```\n<b>x</b> & \"q\"\n```",
	      MONO("```") BR MONO("&lt;b&gt;x&lt;/b&gt; &amp; &quot;q&quot;") BR
	      MONO("```"));
	/* not at the start of the line: not a block */
	check(" ```\nx\n```", " ```" BR "x" BR MONO("```"));
}

static void
test_quotes(void)
{
	check("> quote", QUOTE("&gt; quote"));
	check("> a\nb", QUOTE("&gt; a") BR "b");
	check("a\n> b", "a" BR QUOTE("&gt; b"));
	check("> *x*", QUOTE("&gt; <b>*x*</b>"));
	check(">no space", QUOTE("&gt; no space"));
	check(">", QUOTE("&gt; "));
	check("> a\n> b\nc", QUOTE("&gt; a") BR QUOTE("&gt; b") BR "c");
	/* only the first white space character after > is dropped */
	check(">  x", QUOTE("&gt;  x"));
	/* example 6: nested quotation */
	check(">> That that is, is.\n> Said the old hermit of Prague.\nWho?",
	      QUOTE("&gt; " QUOTE("&gt; That that is, is.")) BR
	      QUOTE("&gt; Said the old hermit of Prague.") BR "Who?");
	/* example 4: the quote ends the preformatted block */
	check("> ```\n> (println \"Hello, world!\")\nThe entire blockquote is a "
	      "preformatted text block, but this line is plaintext!",
	      QUOTE("&gt; " MONO("```")) BR
	      QUOTE("&gt; " MONO("(println &quot;Hello, world!&quot;)")) BR
	      "The entire blockquote is a preformatted text block, but this line "
	      "is plaintext!");
	/* a quote inside a block of lines: spans stay on their own line */
	check("> *a\n> b*", QUOTE("&gt; *a") BR QUOTE("&gt; b*"));
	/* a smiley that looks like a quote is styled (that is what <unstyled>
	 * is for) */
	check("> _ <", QUOTE("&gt; _ &lt;"));
}

static void
test_quote_depth(void)
{
	GString *deep = g_string_new(NULL);
	char *r;
	guint i;

	for (i = 0; i < 60000; i++)
		g_string_append_c(deep, '>');
	g_string_append(deep, "x");
	r = x2_styling_render(deep->str);
	g_assert_nonnull(r);
	/* the first X2_STYLING_MAX_DEPTH levels are quotes, the rest is text */
	g_assert_true(g_str_has_suffix(r, "x</font></font></font></font></font>"
	                               "</font></font></font>"));
	g_free(r);
	g_string_free(deep, TRUE);
}

static void
test_escaping(void)
{
	check("*<script>alert(1)</script>*",
	      "<b>*&lt;script&gt;alert(1)&lt;/script&gt;*</b>");
	check("*a & b*", "<b>*a &amp; b*</b>");
	check("*\"q\" 'r'*", "<b>*&quot;q&quot; 'r'*</b>");
	check("> <img src=x onerror=y>", QUOTE("&gt; &lt;img src=x onerror=y&gt;"));
	/* an entity in the text is text: no decoding, no double decoding */
	check("*&amp;*", "<b>*&amp;amp;*</b>");
	check("*&lt;b&gt;*", "<b>*&amp;lt;b&amp;gt;*</b>");
	check("x < y *z*", "x &lt; y <b>*z*</b>");
	check("*z* <font color=red>", "<b>*z*</b> &lt;font color=red&gt;");
	/* attribute-looking text between spans */
	check("*a*\"><script>", "<b>*a*</b>&quot;&gt;&lt;script&gt;");
}

static void
test_links(void)
{
	/* underscores inside links never style */
	check("https://example.com/a_b_c", NULL);
	check("https://example.com/_x_", NULL);
	check("see https://example.com/a_b_ and _it_",
	      "see https://example.com/a_b_ and <i>_it_</i>");
	check("xmpp:user@example.org?message_x_y", NULL);
	check("mailto:a_b_c@example.org", NULL);
	check("_x_ https://a.example/b_c_d", "<i>_x_</i> https://a.example/b_c_d");
	/* a link inside a span, which may end with the closing directive */
	check("_see https://example.com/x_", "<i>_see https://example.com/x_</i>");
	check("*https://example.com/a*b*", "<b>*https://example.com/a*b*</b>");
	check("_https://example.com/x_", "<i>_https://example.com/x_</i>");
	check("*see https://e.com/a_b* ok", "<b>*see https://e.com/a_b*</b> ok");
	/* a link with markup characters is escaped */
	check("*http://a.example/<b>*", "<b>*http://a.example/&lt;b&gt;*</b>");
	/* a word that only looks like a scheme is not a link */
	check("a:b _x_", "a:b <i>_x_</i>");
	check("x://y_z_ w", NULL);
}

static void
test_unicode(void)
{
	check("\xf0\x9f\x98\x80 *bold* \xf0\x9f\x98\x80",
	      "\xf0\x9f\x98\x80 <b>*bold*</b> \xf0\x9f\x98\x80");
	check("*\xf0\x9f\x98\x80*", "<b>*\xf0\x9f\x98\x80*</b>");
	check("\xf0\x9f\x98\x80*x*", NULL);
	check("*x*\xf0\x9f\x98\x80", "<b>*x*</b>\xf0\x9f\x98\x80");
	check("_\xc3\xa9_", "<i>_\xc3\xa9_</i>");
	check("\xc3\xa9*x*", NULL);
	check("*a\xcc\x81*", "<b>*a\xcc\x81*</b>");
	check("*\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d*",
	      "<b>*\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d*</b>");
	check("`\xe2\x82\xac` ~\xe6\x97\xa5\xe6\x9c\xac~",
	      MONO("`\xe2\x82\xac`") " <s>~\xe6\x97\xa5\xe6\x9c\xac~</s>");
	/* a zero width joiner emoji sequence in a span */
	check("*\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9*",
	      "<b>*\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9*</b>");
}

static void
test_lines(void)
{
	check("*a*\r\n*b*", "<b>*a*</b>" BR "<b>*b*</b>");
	check("*a*\n\n*b*", "<b>*a*</b>" BR BR "<b>*b*</b>");
	check("*a*\n", "<b>*a*</b>" BR);
	check("*a\nb*", NULL);
	check("  _x_  ", "  <i>_x_</i>  ");
	check("a\n_b_\nc", "a" BR "<i>_b_</i>" BR "c");
}

static void
test_hostile(void)
{
	GString *s = g_string_new(NULL);
	char *r;
	guint i;

	/* invalid UTF-8 is not styled, not parsed */
	check("\xff*x*", NULL);
	check("*x*\xc3", NULL);
	check("*\xc0\xaf*", NULL);
	/* too long */
	for (i = 0; i <= X2_STYLING_MAX_BODY; i++)
		g_string_append_c(s, 'a');
	g_string_overwrite(s, 0, "*x* ");
	check(s->str, NULL);
	g_string_truncate(s, 0);

	/* openers that never close: the work stays linear */
	for (i = 0; i < 20000; i++)
		g_string_append(s, "_a ");
	check(s->str, NULL);
	g_string_truncate(s, 0);
	for (i = 0; i < 5000; i++)
		g_string_append(s, "*a _b ~c `d ");
	check(s->str, NULL);
	g_string_truncate(s, 0);

	/* many spans */
	for (i = 0; i < 5000; i++)
		g_string_append(s, "*a* ");
	r = x2_styling_render(s->str);
	g_assert_nonnull(r);
	g_assert_true(g_str_has_prefix(r, "<b>*a*</b> <b>*a*</b> "));
	g_free(r);
	g_string_truncate(s, 0);

	/* deep nesting is bounded by the four kinds */
	for (i = 0; i < 1000; i++)
		g_string_append(s, "*_~");
	g_string_append(s, "x");
	for (i = 0; i < 1000; i++)
		g_string_append(s, "~_*");
	r = x2_styling_render(s->str);
	g_free(r);
	g_string_free(s, TRUE);
}

/* The largest body (64 KiB) of directive soup renders in well under a
 * second: opener_ok() and url_at() run at every position and must not walk
 * back over the whole run of directives each time (this took 15 to 35 s). */
static void
test_hostile_time(void)
{
	static const char *const unit[] = {
		"*", "*_", "*_*_", "_~_~", "*_~`", "*_~", "_*", "~`", "*_*_~",
		NULL
	};
	guint u;

	/* the last round is "*" followed by "_~_~...": a long chain of two
	 * kinds after one opener */

	for (u = 0; u < G_N_ELEMENTS(unit); u++) {
		GString *s = g_string_new(NULL);
		GTimer *t = g_timer_new();
		char *r;

		if (unit[u] == NULL)
			g_string_append_c(s, '*');
		while (s->len + 8 < X2_STYLING_MAX_BODY)
			g_string_append(s, unit[u] != NULL ? unit[u] : "_~");
		g_string_append(s, "x");
		r = x2_styling_render(s->str);
		g_free(r);
		g_assert_cmpfloat(g_timer_elapsed(t, NULL), <, 1.0);
		g_timer_destroy(t);
		g_string_free(s, TRUE);
	}
}

int
main(int argc, char **argv)
{
	x2_test_init(&argc, &argv);
	g_test_add_func("/styling/spans", test_spans);
	g_test_add_func("/styling/xep-examples", test_xep_examples);
	g_test_add_func("/styling/plain-untouched", test_plain_untouched);
	g_test_add_func("/styling/whitespace-rules", test_whitespace_rules);
	g_test_add_func("/styling/nesting", test_nesting);
	g_test_add_func("/styling/code-spans", test_code_spans);
	g_test_add_func("/styling/pre-blocks", test_pre_blocks);
	g_test_add_func("/styling/quotes", test_quotes);
	g_test_add_func("/styling/quote-depth", test_quote_depth);
	g_test_add_func("/styling/escaping", test_escaping);
	g_test_add_func("/styling/links", test_links);
	g_test_add_func("/styling/unicode", test_unicode);
	g_test_add_func("/styling/lines", test_lines);
	g_test_add_func("/styling/hostile", test_hostile);
	g_test_add_func("/styling/hostile-time", test_hostile_time);
	return g_test_run();
}
