/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file certbind.c tls-server-end-point channel binding, see certbind.h
 */
#include "certbind.h"

#include <string.h>

#define PEM_BEGIN "-----BEGIN CERTIFICATE-----"
#define PEM_END "-----END CERTIFICATE-----"

guint8 *
x2_cb_pem_to_der(const char *pem, gsize *der_len)
{
	const char *b, *e;
	char *body;
	guint8 *der;
	gsize len = 0;
	const char *p;

	g_return_val_if_fail(pem != NULL && der_len != NULL, NULL);
	*der_len = 0;
	b = strstr(pem, PEM_BEGIN);
	if (b == NULL)
		return NULL;
	b += strlen(PEM_BEGIN);
	e = strstr(b, PEM_END);
	if (e == NULL)
		return NULL;
	/* only base64 and white space between the markers */
	for (p = b; p < e; p++)
		if (!(g_ascii_isalnum(*p) || *p == '+' || *p == '/' ||
		      *p == '=' || g_ascii_isspace(*p)))
			return NULL;
	body = g_strndup(b, (gsize)(e - b));
	der = g_base64_decode(body, &len);
	g_free(body);
	if (der == NULL || len == 0) {
		g_free(der);
		return NULL;
	}
	*der_len = len;
	return der;
}

/*
 * Reads one DER TLV at *p (bounded by end): returns the tag, sets *val and
 * *val_len to the contents and advances *p past it.  -1 on any error.
 * Definite lengths up to 4 octets only (certificates never need more).
 */
static int
der_next(const guint8 **p, const guint8 *end, const guint8 **val,
         gsize *val_len)
{
	const guint8 *q = *p;
	gsize len;
	int tag;

	if (end - q < 2)
		return -1;
	tag = *q++;
	if ((tag & 0x1f) == 0x1f)
		return -1;          /* high tag numbers: not in this walk */
	if (*q < 0x80) {
		len = *q++;
	} else {
		int n = *q++ & 0x7f, i;

		if (n == 0 || n > 4 || end - q < n)
			return -1;  /* indefinite or oversized length */
		for (len = 0, i = 0; i < n; i++)
			len = (len << 8) | *q++;
		if (len < 0x80)
			return -1;  /* not minimal: not DER */
	}
	if ((gsize)(end - q) < len)
		return -1;
	*val = q;
	*val_len = len;
	*p = q + len;
	return tag;
}

typedef struct {
	const guint8 *oid;
	gsize len;
	GChecksumType hash;
} SigAlg;

/* DER contents of the OIDs; MD5 and SHA-1 map to SHA-256 (RFC 5929). */
static const guint8 md5_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 4 };
static const guint8 sha1_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 5 };
static const guint8 sha256_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 11 };
static const guint8 sha384_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 12 };
static const guint8 sha512_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 13 };
static const guint8 sha1_ecdsa[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 1 };
static const guint8 sha256_ecdsa[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 2 };
static const guint8 sha384_ecdsa[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 3 };
static const guint8 sha512_ecdsa[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 4 };
static const guint8 sha1_dsa[] = { 0x2a, 0x86, 0x48, 0xce, 0x38, 4, 3 };
static const guint8 sha256_dsa[] = { 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 3, 2 };

#define ALG(o, h) { o, sizeof(o), h }
static const SigAlg sig_algs[] = {
	ALG(md5_rsa, G_CHECKSUM_SHA256),
	ALG(sha1_rsa, G_CHECKSUM_SHA256),
	ALG(sha256_rsa, G_CHECKSUM_SHA256),
	ALG(sha384_rsa, G_CHECKSUM_SHA384),
	ALG(sha512_rsa, G_CHECKSUM_SHA512),
	ALG(sha1_ecdsa, G_CHECKSUM_SHA256),
	ALG(sha256_ecdsa, G_CHECKSUM_SHA256),
	ALG(sha384_ecdsa, G_CHECKSUM_SHA384),
	ALG(sha512_ecdsa, G_CHECKSUM_SHA512),
	ALG(sha1_dsa, G_CHECKSUM_SHA256),
	ALG(sha256_dsa, G_CHECKSUM_SHA256),
};

gboolean
x2_cb_tls_server_end_point(const guint8 *der, gsize der_len,
                           guint8 **out, gsize *out_len)
{
	const guint8 *p = der, *end = der + der_len, *cert, *v, *alg;
	gsize cert_len, v_len, alg_len, i;

	g_return_val_if_fail(out != NULL && out_len != NULL, FALSE);
	*out = NULL;
	*out_len = 0;
	if (der == NULL || der_len == 0)
		return FALSE;

	/* Certificate ::= SEQUENCE, covering the whole input */
	if (der_next(&p, end, &cert, &cert_len) != 0x30 || p != end)
		return FALSE;
	p = cert;
	end = cert + cert_len;
	/* tbsCertificate SEQUENCE */
	if (der_next(&p, end, &v, &v_len) != 0x30)
		return FALSE;
	/* signatureAlgorithm AlgorithmIdentifier ::= SEQUENCE { OID, ... } */
	if (der_next(&p, end, &alg, &alg_len) != 0x30)
		return FALSE;
	/* signatureValue BIT STRING, then nothing */
	if (der_next(&p, end, &v, &v_len) != 0x03 || p != end)
		return FALSE;
	p = alg;
	if (der_next(&p, alg + alg_len, &v, &v_len) != 0x06)
		return FALSE;

	for (i = 0; i < G_N_ELEMENTS(sig_algs); i++) {
		if (sig_algs[i].len == v_len &&
		    memcmp(sig_algs[i].oid, v, v_len) == 0) {
			GChecksum *c = g_checksum_new(sig_algs[i].hash);
			gsize n = (gsize)g_checksum_type_get_length(
				sig_algs[i].hash);

			*out = g_malloc(n);
			*out_len = n;
			g_checksum_update(c, der, (gssize)der_len);
			g_checksum_get_digest(c, *out, out_len);
			g_checksum_free(c);
			return TRUE;
		}
	}
	return FALSE;
}
