/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/* Unit tests of core/certbind.c: tls-server-end-point (RFC 5929 4.1).
 * Throwaway self-signed test certificates (openssl req -x509), expected
 * values from `openssl x509 -outform DER | sha256sum` and friends. */
#include <glib.h>
#include <string.h>

#include "certbind.h"

static const char pem_ec_sha256[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBSjCB8qADAgECAhRvmWumGFKnAgjICH/uvRjQ8gol/TAKBggqhkjOPQQDAjAM\n"
	"MQowCAYDVQQDDAF0MB4XDTI2MTIwNTE2MDUwNVoXDTM2MTIwMjE2MDUwNVowDDEK\n"
	"MAgGA1UEAwwBdDBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABF81Mun2waQ3BeVc\n"
	"VhPhQV5flmadhsEBDBr1cOgMEIiofEQECkjvzxzhwk+KSkMUd4i3nt+Pf1N3e/zi\n"
	"2K5SpE2jMjAwMB0GA1UdDgQWBBRTwU9DeUIffbo6Llh1XD+80tFphTAPBgNVHRMB\n"
	"Af8EBTADAQH/MAoGCCqGSM49BAMCA0cAMEQCIBrHTczxLBhJ3Wvah9Gx2NoLEyjv\n"
	"cgV0DLVXFUDwcqTKAiBIoB3e7DUWAgDrsukoDYCFZ7DPXO+x1Tx3ipdpyJClEQ==\n"
	"-----END CERTIFICATE-----\n";

static const char pem_ec_sha384[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBSzCB8qADAgECAhRxEB5mhIjk6oJyT+08CFZd3DqBRzAKBggqhkjOPQQDAzAM\n"
	"MQowCAYDVQQDDAF0MB4XDTI2MTIwNTE2MDUwNVoXDTM2MTIwMjE2MDUwNVowDDEK\n"
	"MAgGA1UEAwwBdDBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABF81Mun2waQ3BeVc\n"
	"VhPhQV5flmadhsEBDBr1cOgMEIiofEQECkjvzxzhwk+KSkMUd4i3nt+Pf1N3e/zi\n"
	"2K5SpE2jMjAwMB0GA1UdDgQWBBRTwU9DeUIffbo6Llh1XD+80tFphTAPBgNVHRMB\n"
	"Af8EBTADAQH/MAoGCCqGSM49BAMDA0gAMEUCIQCh1Ay75rYik4e5OtO9uI8PMMp3\n"
	"Xml+S1ovCKGleqa5YQIgK5kS9hdae2K9eTBtiSfm/js3yTwKxZ9E0lVYoGTgczE=\n"
	"-----END CERTIFICATE-----\n";

static const char pem_ec_sha1[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBSTCB8aADAgECAhQJEghRCbShkzh+1dZYsGYyPhXP3DAJBgcqhkjOPQQBMAwx\n"
	"CjAIBgNVBAMMAXQwHhcNMjYxMjA1MTYwNTA1WhcNMzYxMjAyMTYwNTA1WjAMMQow\n"
	"CAYDVQQDDAF0MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEXzUy6fbBpDcF5VxW\n"
	"E+FBXl+WZp2GwQEMGvVw6AwQiKh8RAQKSO/PHOHCT4pKQxR3iLee349/U3d7/OLY\n"
	"rlKkTaMyMDAwHQYDVR0OBBYEFFPBT0N5Qh99ujouWHVcP7zS0WmFMA8GA1UdEwEB\n"
	"/wQFMAMBAf8wCQYHKoZIzj0EAQNIADBFAiBXP3H9z+vNcL8OSlNR+H/nLYEMQX+S\n"
	"rYtMCHYUXZOQnAIhAPRWAbQqAbTulJqR55zN1XTsUzKEAWCZbzxYcWEw11om\n"
	"-----END CERTIFICATE-----\n";

static const char pem_rsa_sha512[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIB0zCCATygAwIBAgIUD+57dYUGszWqtZ59Kh9wb2F+3PUwDQYJKoZIhvcNAQEN\n"
	"BQAwDDEKMAgGA1UEAwwBdDAeFw0yNjEyMDUxNjA1MTJaFw0zNjEyMDIxNjA1MTJa\n"
	"MAwxCjAIBgNVBAMMAXQwgZ8wDQYJKoZIhvcNAQEBBQADgY0AMIGJAoGBAMbLqn02\n"
	"j3lq6afnJi/+kwhrp8MJG8LRq8GcncBnK6GbGPEeEeOcaUWETSaNZVSDyhPoWRky\n"
	"0IKJ8SE59eVMhGmVQdrygRX1yuOUxOTapGmapN8aChDsfwZZjdxnDocABzMWaI5V\n"
	"NSydKs1ZnsAXhKVNrGQBdiOrO2XISc2QA/E5AgMBAAGjMjAwMB0GA1UdDgQWBBTS\n"
	"vqSmSYM2ZybFZY34/bEsbuBvLzAPBgNVHRMBAf8EBTADAQH/MA0GCSqGSIb3DQEB\n"
	"DQUAA4GBACVA0xCz6WJXT96QLvsqeKchk9WSNOc5WfeDUaj6kU/EQfGMoFeKHwkH\n"
	"Okgl865gM8BEk/hozoH8fexubRR4KiJou86bYt1kA4ve1qXIYzgJhmQb0EXJRdCg\n"
	"z9a2OfHGO3UsPXQv7frmmmfDH9FIlxRD2YMenB8GgBfnNL2i0C0c\n"
	"-----END CERTIFICATE-----\n";

static const char pem_ed25519[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBCzCBvqADAgECAhQjo7k2AegqxDHbNs+0hsmg/xFSujAFBgMrZXAwDDEKMAgG\n"
	"A1UEAwwBdDAeFw0yNjEyMDUxNjA1MDVaFw0zNjEyMDIxNjA1MDVaMAwxCjAIBgNV\n"
	"BAMMAXQwKjAFBgMrZXADIQDFnntv8kVboEEHerbZlP+4ytPCWJKIoSgsdhu8UB4E\n"
	"16MyMDAwHQYDVR0OBBYEFNlHEAclw+36A0jSty/nY76XdxK6MA8GA1UdEwEB/wQF\n"
	"MAMBAf8wBQYDK2VwA0EAXWhocDIwrYdV8VmmyZGTesNwXlHmxt8L3z4zqQ7cMc/s\n"
	"ujnyc7wN/Zulfjz0VO5mTfsNyl8f09oL8ppD/jnoBg==\n"
	"-----END CERTIFICATE-----\n";

static void
check(const char *pem, GChecksumType expect_type, const char *expect_hex)
{
	gsize der_len = 0, len = 0, i;
	guint8 *der = x2_cb_pem_to_der(pem, &der_len);
	guint8 *out = NULL;
	char *hex;

	g_assert_nonnull(der);
	g_assert_true(x2_cb_tls_server_end_point(der, der_len, &out, &len));
	g_assert_cmpuint(len, ==,
	                 (gsize)g_checksum_type_get_length(expect_type));
	hex = g_malloc0(len * 2 + 1);
	for (i = 0; i < len; i++)
		g_snprintf(hex + 2 * i, 3, "%02x", out[i]);
	g_assert_cmpstr(hex, ==, expect_hex);
	g_free(hex);
	g_free(out);
	g_free(der);
}

static void
test_ecdsa_sha256(void)
{
	check(pem_ec_sha256, G_CHECKSUM_SHA256,
	      "4f9173b2d7183f0ab3fb9c0d10772155696a6209085a667f952eb4f0ef5a7915");
}

static void
test_ecdsa_sha1_upgraded(void)
{
	/* SHA-1 signature: the binding uses SHA-256 */
	check(pem_ec_sha1, G_CHECKSUM_SHA256,
	      "fac235c578a901a29871b38bfe277e8262d7a501a942d490827fb7b7e2098ff7");
}

static void
test_ecdsa_sha384(void)
{
	check(pem_ec_sha384, G_CHECKSUM_SHA384,
	      "143f61018ce4b6bf5803d102a64241ca31f94db769cc18bf"
	      "40e61952812fa9fdca1c7cf63a3448b6aed2604fb0ba09d0");
}

static void
test_rsa_sha512(void)
{
	check(pem_rsa_sha512, G_CHECKSUM_SHA512,
	      "508d1c8bd5c1be6e10ee321669198a9d6c191351bb0fc9bfee485d422c2971fb"
	      "0abae507062035740074a6126d4a4b67e1de6ac6c7622786eb9ef768c46acfe9");
}

static void
test_unsupported_and_malformed(void)
{
	gsize der_len = 0, len = 99, i;
	guint8 *der = x2_cb_pem_to_der(pem_ed25519, &der_len);
	guint8 *out = NULL, *copy;

	/* Ed25519: no hash defined, no binding */
	g_assert_nonnull(der);
	g_assert_false(x2_cb_tls_server_end_point(der, der_len, &out, &len));
	g_assert_null(out);
	g_assert_cmpuint(len, ==, 0);
	g_free(der);

	/* every truncation of a good certificate is refused */
	der = x2_cb_pem_to_der(pem_ec_sha256, &der_len);
	g_assert_nonnull(der);
	for (i = 0; i < der_len; i++) {
		g_assert_false(x2_cb_tls_server_end_point(der, i, &out, &len));
		g_assert_null(out);
	}
	/* trailing garbage after the certificate */
	copy = g_malloc(der_len + 1);
	memcpy(copy, der, der_len);
	copy[der_len] = 0;
	g_assert_false(x2_cb_tls_server_end_point(copy, der_len + 1, &out,
	                                          &len));
	/* a corrupted outer tag */
	copy[0] = 0x31;
	g_assert_false(x2_cb_tls_server_end_point(copy, der_len, &out, &len));
	g_free(copy);
	g_free(der);
	g_assert_false(x2_cb_tls_server_end_point(NULL, 0, &out, &len));
}

static void
test_pem(void)
{
	gsize len = 7;

	g_assert_null(x2_cb_pem_to_der("no pem here", &len));
	g_assert_cmpuint(len, ==, 0);
	g_assert_null(x2_cb_pem_to_der("-----BEGIN CERTIFICATE-----\nAAAA\n",
	                               &len));
	g_assert_null(x2_cb_pem_to_der("-----BEGIN CERTIFICATE-----\nA*AA\n"
	                               "-----END CERTIFICATE-----\n", &len));
	g_assert_null(x2_cb_pem_to_der("-----BEGIN CERTIFICATE-----\n\n"
	                               "-----END CERTIFICATE-----\n", &len));
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/certbind/ecdsa-sha256", test_ecdsa_sha256);
	g_test_add_func("/certbind/ecdsa-sha1-upgraded",
	                test_ecdsa_sha1_upgraded);
	g_test_add_func("/certbind/ecdsa-sha384", test_ecdsa_sha384);
	g_test_add_func("/certbind/rsa-sha512", test_rsa_sha512);
	g_test_add_func("/certbind/unsupported-and-malformed",
	                test_unsupported_and_malformed);
	g_test_add_func("/certbind/pem", test_pem);
	return g_test_run();
}
