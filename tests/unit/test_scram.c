/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/scram.c: RFC 5802 / RFC 7677 test vectors, channel
 * binding headers (vectors cross-checked with Python hashlib/hmac), and the
 * rejection of malformed or hostile server messages. */
#include <glib.h>
#include <string.h>

#include "scram.h"

#define SHA1_CNONCE "fyko+d2lbbFgONRv9qkxdawL"
#define SHA1_SFIRST "r=fyko+d2lbbFgONRv9qkxdawL3rfcNHYJY1ZVvWVs7j," \
	"s=QSXCR+Q6sek8bf92,i=4096"
#define SHA256_CNONCE "rOprNGfwEbeRWgbNEkqO"
#define SHA256_SFIRST "r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0," \
	"s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096"

static X2Scram *
started(X2ScramHash h, const char *cnonce)
{
	X2Scram *s = x2_scram_new(h, "user", "pencil", cnonce,
	                          X2_SCRAM_CB_NONE, NULL, NULL, 0);
	char *first;

	g_assert_nonnull(s);
	first = x2_scram_client_first(s);
	g_free(first);
	return s;
}

static void
run_vector(X2ScramHash h, const char *cnonce, const char *sfirst,
           const char *expect_first, const char *expect_final,
           const char *sfinal)
{
	X2Scram *s = x2_scram_new(h, "user", "pencil", cnonce,
	                          X2_SCRAM_CB_NONE, NULL, NULL, 0);
	X2ScramError err = X2_SCRAM_ERR_STATE;
	char *out;

	out = x2_scram_client_first(s);
	g_assert_cmpstr(out, ==, expect_first);
	g_free(out);
	out = x2_scram_client_final(s, sfirst, &err);
	g_assert_cmpint(err, ==, X2_SCRAM_OK);
	g_assert_cmpstr(out, ==, expect_final);
	g_free(out);
	g_assert_false(x2_scram_verified(s));
	g_assert_true(x2_scram_verify_server_final(s, sfinal, &err, NULL));
	g_assert_cmpint(err, ==, X2_SCRAM_OK);
	g_assert_true(x2_scram_verified(s));
	x2_scram_free(s);
}

static void
test_rfc5802_sha1(void)
{
	run_vector(X2_SCRAM_SHA1, SHA1_CNONCE, SHA1_SFIRST,
	           "n,,n=user,r=" SHA1_CNONCE,
	           "c=biws,r=fyko+d2lbbFgONRv9qkxdawL3rfcNHYJY1ZVvWVs7j,"
	           "p=v0X8v3Bz2T0CJGbJQyF0X+HI4Ts=",
	           "v=rmF9pqV8S7suAoZWja4dJRkFsKQ=");
}

static void
test_rfc7677_sha256(void)
{
	run_vector(X2_SCRAM_SHA256, SHA256_CNONCE, SHA256_SFIRST,
	           "n,,n=user,r=" SHA256_CNONCE,
	           "c=biws,r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
	           "p=dHzbZapWIk4jUhN+Ute9ytag9zjfMHgsqmmiz7AndVQ=",
	           "v=6rriTRBi23WpRR/wtup+mMhUZUn/dB5nLTJRsjl95G4=");
}

static void
test_channel_binding(void)
{
	guint8 cb[32];
	X2Scram *s;
	char *out;
	guint i;

	for (i = 0; i < sizeof(cb); i++)
		cb[i] = (guint8)(i + 1);
	s = x2_scram_new(X2_SCRAM_SHA256, "user", "pencil", SHA256_CNONCE,
	                 X2_SCRAM_CB_USED, "tls-server-end-point", cb,
	                 sizeof(cb));
	out = x2_scram_client_first(s);
	g_assert_cmpstr(out, ==, "p=tls-server-end-point,,n=user,r="
	                SHA256_CNONCE);
	g_free(out);
	out = x2_scram_client_final(s, SHA256_SFIRST, NULL);
	g_assert_cmpstr(out, ==,
	                "c=cD10bHMtc2VydmVyLWVuZC1wb2ludCwsAQIDBAUGBwgJCgsMDQ4P"
	                "EBESExQVFhcYGRobHB0eHyA=,"
	                "r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
	                "p=iewnHSRRfTAFmVgKHJEIWEKB8rw3MFGXwSNJNdh1bWA=");
	g_free(out);
	g_assert_true(x2_scram_verify_server_final(s,
		"v=ys6uARKiwMeJBpN/yM+fr+cBjXraLhrVngdONUpXrb4=", NULL, NULL));
	x2_scram_free(s);
}

static void
test_y_flag_and_escaping(void)
{
	X2Scram *s = x2_scram_new(X2_SCRAM_SHA1, "us=,er", "pencil",
	                          SHA1_CNONCE, X2_SCRAM_CB_NOT_OFFERED,
	                          NULL, NULL, 0);
	char *out = x2_scram_client_first(s);

	g_assert_cmpstr(out, ==, "y,,n=us=3D=2Cer,r=" SHA1_CNONCE);
	g_free(out);
	out = x2_scram_client_final(s, SHA1_SFIRST, NULL);
	g_assert_cmpstr(out, ==,
	                "c=eSws,r=fyko+d2lbbFgONRv9qkxdawL3rfcNHYJY1ZVvWVs7j,"
	                "p=XUr5LzpSPH+kBKhZwct4QhPerGM=");
	g_free(out);
	g_assert_true(x2_scram_verify_server_final(s,
		"v=VwjMLeN4GD0YxwWDux+7g+UcHA4=", NULL, NULL));
	x2_scram_free(s);
}

static void
expect_first_fails(const char *sfirst, X2ScramError want)
{
	X2Scram *s = started(X2_SCRAM_SHA1, SHA1_CNONCE);
	X2ScramError err = X2_SCRAM_OK;
	char *out = x2_scram_client_final(s, sfirst, &err);

	if (out != NULL)
		g_error("accepted server-first '%s'", sfirst);
	g_assert_cmpint(err, ==, want);
	x2_scram_free(s);
}

static void
test_bad_server_first(void)
{
	const X2ScramError SYN = X2_SCRAM_ERR_SYNTAX;

	/* nonce: must extend ours, strictly */
	expect_first_fails("r=fyko+d2lbbFgONRv9qkxdawL,s=QSXCR+Q6sek8bf92,i=4096",
	                   X2_SCRAM_ERR_NONCE);
	expect_first_fails("r=XXXX+d2lbbFgONRv9qkxdawL3rfc,s=QSXCR+Q6sek8bf92,"
	                   "i=4096", X2_SCRAM_ERR_NONCE);
	expect_first_fails("r=fyko,s=QSXCR+Q6sek8bf92,i=4096",
	                   X2_SCRAM_ERR_NONCE);
	/* iteration count bounds */
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4095",
	                   X2_SCRAM_ERR_ITERATIONS);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=0",
	                   X2_SCRAM_ERR_ITERATIONS);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=1000001",
	                   X2_SCRAM_ERR_ITERATIONS);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,"
	                   "i=99999999999999999999999", X2_SCRAM_ERR_ITERATIONS);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=-4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096x", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=", SYN);
	/* mandatory extension */
	expect_first_fails("m=foo,r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096",
	                   X2_SCRAM_ERR_EXTENSION);
	expect_first_fails("m=foo", X2_SCRAM_ERR_EXTENSION);
	/* missing, reordered, duplicated or malformed attributes */
	expect_first_fails("r=" SHA1_CNONCE "x", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92", SYN);
	expect_first_fails("s=QSXCR+Q6sek8bf92,r=" SHA1_CNONCE "x,i=4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,i=4096,s=QSXCR+Q6sek8bf92", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096,r=x",
	                   SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096,m=x",
	                   SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096,", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR+Q6sek8bf92,i=4096,xy=1",
	                   SYN);
	/* salt: strict base64, not empty */
	expect_first_fails("r=" SHA1_CNONCE "x,s=,i=4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSXCR*Q6sek8bf92,i=4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QSX,i=4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x,s=QS=CR+Q6sek8bf92,i=4096", SYN);
	/* control characters, spaces, 8-bit */
	expect_first_fails("r=" SHA1_CNONCE "x y,s=QSXCR+Q6sek8bf92,i=4096", SYN);
	expect_first_fails("r=" SHA1_CNONCE "x\xc3\xa9,s=QSXCR+Q6sek8bf92,i=4096",
	                   SYN);
	expect_first_fails("", SYN);
}

static void
test_extension_ignored(void)
{
	/* a well-formed optional extension after i= is allowed (RFC 5802) */
	X2Scram *s = started(X2_SCRAM_SHA1, SHA1_CNONCE);
	X2ScramError err;
	char *out = x2_scram_client_final(s, SHA1_SFIRST ",x=future", &err);

	g_assert_nonnull(out);
	g_assert_cmpint(err, ==, X2_SCRAM_OK);
	g_free(out);
	x2_scram_free(s);
}

static void
test_bad_server_final(void)
{
	X2Scram *s = started(X2_SCRAM_SHA1, SHA1_CNONCE);
	X2ScramError err;
	char *out, *serr = NULL;

	/* out of order: verifier before the client-final */
	g_assert_false(x2_scram_verify_server_final(s,
		"v=rmF9pqV8S7suAoZWja4dJRkFsKQ=", &err, NULL));
	g_assert_cmpint(err, ==, X2_SCRAM_ERR_STATE);

	out = x2_scram_client_final(s, SHA1_SFIRST, &err);
	g_free(out);
	/* second server-first: out of order */
	g_assert_null(x2_scram_client_final(s, SHA1_SFIRST, &err));
	g_assert_cmpint(err, ==, X2_SCRAM_ERR_STATE);

	/* wrong signature (last byte), wrong length, not base64 */
	g_assert_false(x2_scram_verify_server_final(s,
		"v=rmF9pqV8S7suAoZWja4dJRkFsKU=", &err, NULL));
	g_assert_cmpint(err, ==, X2_SCRAM_ERR_VERIFIER);
	g_assert_false(x2_scram_verify_server_final(s, "v=rmF9pqV8", &err,
	                                            NULL));
	g_assert_false(x2_scram_verify_server_final(s, "v=r!F9", &err, NULL));
	g_assert_false(x2_scram_verify_server_final(s, "x=1", &err, NULL));
	g_assert_false(x2_scram_verify_server_final(s, "", &err, NULL));
	g_assert_false(x2_scram_verify_server_final(s,
		"v=rmF9pqV8S7suAoZWja4dJRkFsKQ=,v=x", &err, NULL));
	g_assert_cmpint(err, ==, X2_SCRAM_ERR_SYNTAX);
	/* server error */
	g_assert_false(x2_scram_verify_server_final(s, "e=invalid-proof", &err,
	                                            &serr));
	g_assert_cmpint(err, ==, X2_SCRAM_ERR_SERVER);
	g_assert_cmpstr(serr, ==, "invalid-proof");
	g_free(serr);
	g_assert_false(x2_scram_verified(s));
	/* the right one still works afterwards */
	g_assert_true(x2_scram_verify_server_final(s,
		"v=rmF9pqV8S7suAoZWja4dJRkFsKQ=", &err, NULL));
	x2_scram_free(s);
}

static void
test_bad_arguments(void)
{
	guint8 cb = 1;

	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "*cnonce*");
	g_assert_null(x2_scram_new(X2_SCRAM_SHA1, "user", "pencil", "short",
	                           X2_SCRAM_CB_NONE, NULL, NULL, 0));
	g_test_assert_expected_messages();
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "*cnonce*");
	g_assert_null(x2_scram_new(X2_SCRAM_SHA1, "user", "pencil",
	                           "0123456789abcdef,", X2_SCRAM_CB_NONE, NULL,
	                           NULL, 0));
	g_test_assert_expected_messages();
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "*cb_data*");
	g_assert_null(x2_scram_new(X2_SCRAM_SHA1, "user", "pencil",
	                           SHA1_CNONCE, X2_SCRAM_CB_USED,
	                           "tls-server-end-point", NULL, 0));
	g_test_assert_expected_messages();
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "*");
	g_assert_null(x2_scram_new(X2_SCRAM_SHA1, "user", "pencil",
	                           SHA1_CNONCE, X2_SCRAM_CB_USED, "a,b", &cb,
	                           1));
	g_test_assert_expected_messages();
}

static void
test_helpers(void)
{
	guint8 a[4] = { 1, 2, 3, 4 }, b[4] = { 1, 2, 3, 5 };
	char buf[] = "secret";

	g_assert_true(x2_scram_equal(a, a, 4));
	g_assert_false(x2_scram_equal(a, b, 4));
	g_assert_true(x2_scram_equal(a, b, 3));
	x2_scram_wipe(buf, strlen(buf));
	g_assert_cmpint(memcmp(buf, "\0\0\0\0\0\0", 6), ==, 0);
	g_assert_cmpstr(x2_scram_strerror(X2_SCRAM_ERR_NONCE), ==,
	                "server nonce does not extend ours");
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/scram/rfc5802-sha1", test_rfc5802_sha1);
	g_test_add_func("/scram/rfc7677-sha256", test_rfc7677_sha256);
	g_test_add_func("/scram/channel-binding", test_channel_binding);
	g_test_add_func("/scram/y-flag-and-escaping", test_y_flag_and_escaping);
	g_test_add_func("/scram/bad-server-first", test_bad_server_first);
	g_test_add_func("/scram/extension-ignored", test_extension_ignored);
	g_test_add_func("/scram/bad-server-final", test_bad_server_final);
	g_test_add_func("/scram/bad-arguments", test_bad_arguments);
	g_test_add_func("/scram/helpers", test_helpers);
	return g_test_run();
}
