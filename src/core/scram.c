/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file scram.c SASL SCRAM client, see scram.h
 */
#include "scram.h"

#include <string.h>

#define MAX_HASH 32  /* SHA-256 */

struct _X2Scram {
	GChecksumType ctype;
	gsize hlen;
	char *username;         /* escaped */
	char *password;         /* SASLprep'ed, wiped on free */
	char *cnonce;
	char *gs2_header;       /* "n,,", "y,," or "p=<type>,," */
	GByteArray *cb_data;    /* only for X2_SCRAM_CB_USED */
	char *client_first_bare;
	guint8 server_sig[MAX_HASH];
	int step;               /* 0 new, 1 first sent, 2 final sent, 3 done */
	gboolean verified;
};

void
x2_scram_wipe(gpointer p, gsize len)
{
	volatile guint8 *v = p;

	while (len--)
		*v++ = 0;
}

gboolean
x2_scram_equal(const guint8 *a, const guint8 *b, gsize len)
{
	guint8 diff = 0;
	gsize i;

	for (i = 0; i < len; i++)
		diff |= a[i] ^ b[i];
	return diff == 0;
}

const char *
x2_scram_strerror(X2ScramError err)
{
	switch (err) {
	case X2_SCRAM_OK: return "ok";
	case X2_SCRAM_ERR_SYNTAX: return "malformed server message";
	case X2_SCRAM_ERR_EXTENSION: return "unsupported mandatory extension";
	case X2_SCRAM_ERR_NONCE: return "server nonce does not extend ours";
	case X2_SCRAM_ERR_ITERATIONS: return "iteration count out of bounds";
	case X2_SCRAM_ERR_SERVER: return "server reported an error";
	case X2_SCRAM_ERR_VERIFIER: return "server signature mismatch";
	case X2_SCRAM_ERR_STATE: return "message out of order";
	}
	return "unknown error";
}

static void
str_wipe_free(char *s)
{
	if (s != NULL) {
		x2_scram_wipe(s, strlen(s));
		g_free(s);
	}
}

/* Printable ASCII without ",": a nonce or a cb type character set. */
static gboolean
is_printable(const char *s, gboolean allow_comma)
{
	for (; *s; s++)
		if (*s < 0x21 || *s > 0x7e || (!allow_comma && *s == ','))
			return FALSE;
	return TRUE;
}

static char *
escape_username(const char *in)
{
	GString *out = g_string_sized_new(strlen(in) + 8);

	for (; *in; in++) {
		if (*in == '=')
			g_string_append(out, "=3D");
		else if (*in == ',')
			g_string_append(out, "=2C");
		else
			g_string_append_c(out, *in);
	}
	return g_string_free(out, FALSE);
}

X2Scram *
x2_scram_new(X2ScramHash hash, const char *username, const char *password,
             const char *cnonce, X2ScramCb cb, const char *cb_type,
             const guint8 *cb_data, gsize cb_len)
{
	X2Scram *s;

	g_return_val_if_fail(username != NULL && *username != '\0', NULL);
	g_return_val_if_fail(password != NULL, NULL);
	g_return_val_if_fail(cnonce != NULL && strlen(cnonce) >= 16 &&
	                     is_printable(cnonce, FALSE), NULL);
	g_return_val_if_fail(hash == X2_SCRAM_SHA1 || hash == X2_SCRAM_SHA256,
	                     NULL);
	if (cb == X2_SCRAM_CB_USED) {
		const char *c;

		g_return_val_if_fail(cb_type != NULL && *cb_type != '\0', NULL);
		g_return_val_if_fail(cb_data != NULL && cb_len > 0, NULL);
		for (c = cb_type; *c; c++)
			g_return_val_if_fail(g_ascii_isalnum(*c) || *c == '.' ||
			                     *c == '-', NULL);
	}

	s = g_new0(X2Scram, 1);
	s->ctype = hash == X2_SCRAM_SHA256 ? G_CHECKSUM_SHA256 : G_CHECKSUM_SHA1;
	s->hlen = (gsize)g_checksum_type_get_length(s->ctype);
	s->username = escape_username(username);
	s->password = g_strdup(password);
	s->cnonce = g_strdup(cnonce);
	switch (cb) {
	case X2_SCRAM_CB_USED:
		s->gs2_header = g_strdup_printf("p=%s,,", cb_type);
		s->cb_data = g_byte_array_sized_new((guint)cb_len);
		g_byte_array_append(s->cb_data, cb_data, (guint)cb_len);
		break;
	case X2_SCRAM_CB_NOT_OFFERED:
		s->gs2_header = g_strdup("y,,");
		break;
	case X2_SCRAM_CB_NONE:
	default:
		s->gs2_header = g_strdup("n,,");
		break;
	}
	s->client_first_bare = g_strdup_printf("n=%s,r=%s", s->username,
	                                       s->cnonce);
	return s;
}

void
x2_scram_free(X2Scram *s)
{
	if (s == NULL)
		return;
	str_wipe_free(s->password);
	x2_scram_wipe(s->server_sig, sizeof(s->server_sig));
	g_free(s->username);
	g_free(s->cnonce);
	g_free(s->gs2_header);
	if (s->cb_data != NULL)
		g_byte_array_unref(s->cb_data);
	g_free(s->client_first_bare);
	g_free(s);
}

char *
x2_scram_client_first(X2Scram *s)
{
	g_return_val_if_fail(s != NULL, NULL);
	g_return_val_if_fail(s->step == 0 || s->step == 1, NULL);

	s->step = 1;
	return g_strconcat(s->gs2_header, s->client_first_bare, NULL);
}

static void
hmac(GChecksumType t, const guint8 *key, gsize key_len,
     const void *data, gsize len, guint8 *out, gsize hlen)
{
	GHmac *h = g_hmac_new(t, key, key_len);
	gsize n = hlen;

	g_hmac_update(h, data, (gssize)len);
	g_hmac_get_digest(h, out, &n);
	g_hmac_unref(h);
}

/* RFC 5802 Hi() = PBKDF2 with HMAC, one block. */
static void
hi(X2Scram *s, const guint8 *salt, gsize salt_len, guint iterations,
   guint8 *out)
{
	GHmac *base = g_hmac_new(s->ctype, (const guchar *)s->password,
	                         strlen(s->password));
	GHmac *h = g_hmac_copy(base);
	guint8 u[MAX_HASH];
	gsize n = s->hlen, j;
	guint i;

	g_hmac_update(h, salt, (gssize)salt_len);
	g_hmac_update(h, (const guchar *)"\0\0\0\1", 4);
	g_hmac_get_digest(h, u, &n);
	g_hmac_unref(h);
	memcpy(out, u, s->hlen);

	for (i = 1; i < iterations; i++) {
		h = g_hmac_copy(base);
		g_hmac_update(h, u, (gssize)s->hlen);
		n = s->hlen;
		g_hmac_get_digest(h, u, &n);
		g_hmac_unref(h);
		for (j = 0; j < s->hlen; j++)
			out[j] ^= u[j];
	}
	x2_scram_wipe(u, sizeof(u));
	g_hmac_unref(base);
}

static void
hash(X2Scram *s, const guint8 *data, gsize len, guint8 *out)
{
	GChecksum *c = g_checksum_new(s->ctype);
	gsize n = s->hlen;

	g_checksum_update(c, data, (gssize)len);
	g_checksum_get_digest(c, out, &n);
	g_checksum_free(c);
}

/* Strict base64: alphabet, padding only at the end, length % 4 == 0. */
static guint8 *
b64_decode(const char *in, gsize *out_len)
{
	gsize len = strlen(in), i, pad = 0;

	if (len == 0 || len % 4 != 0)
		return NULL;
	for (i = 0; i < len; i++) {
		char c = in[i];

		if (c == '=') {
			if (i < len - 2)
				return NULL;
			pad++;
		} else if (pad > 0 ||
		           !(g_ascii_isalnum(c) || c == '+' || c == '/')) {
			return NULL;
		}
	}
	return g_base64_decode(in, out_len);
}

/* "a=value": one ASCII letter, "=", a non-empty value. */
static gboolean
is_attr(const char *f, char *name)
{
	if (!g_ascii_isalpha(f[0]) || f[1] != '=' || f[2] == '\0')
		return FALSE;
	*name = f[0];
	return TRUE;
}

/* Optional extensions after the mandatory attributes: well-formed, and
 * never one of the attributes the message already defines. */
static gboolean
extensions_ok(char **f, const char *taken)
{
	char name;

	for (; *f != NULL; f++)
		if (!is_attr(*f, &name) || name == 'm' ||
		    strchr(taken, name) != NULL)
			return FALSE;
	return TRUE;
}

static gboolean
parse_iterations(const char *v, guint *out, X2ScramError *err)
{
	guint64 n = 0;
	const char *p;

	if (*v == '\0')
		goto syntax;
	for (p = v; *p; p++) {
		if (!g_ascii_isdigit(*p))
			goto syntax;
		n = n * 10 + (guint64)(*p - '0');
		if (n > X2_SCRAM_MAX_ITERATIONS) {
			*err = X2_SCRAM_ERR_ITERATIONS;
			return FALSE;
		}
	}
	if (n < X2_SCRAM_MIN_ITERATIONS) {
		*err = X2_SCRAM_ERR_ITERATIONS;
		return FALSE;
	}
	*out = (guint)n;
	return TRUE;
syntax:
	*err = X2_SCRAM_ERR_SYNTAX;
	return FALSE;
}

char *
x2_scram_client_final(X2Scram *s, const char *server_first,
                      X2ScramError *err)
{
	X2ScramError dummy;
	char **f = NULL;
	guint8 *salt = NULL;
	gsize salt_len = 0;
	guint iterations = 0;
	GByteArray *cbind;
	char *cbind64, *without_proof, *auth, *proof64, *out = NULL;
	guint8 salted[MAX_HASH], client_key[MAX_HASH], stored_key[MAX_HASH];
	guint8 client_sig[MAX_HASH], server_key[MAX_HASH], proof[MAX_HASH];
	gsize i;

	if (err == NULL)
		err = &dummy;
	*err = X2_SCRAM_ERR_SYNTAX;
	g_return_val_if_fail(s != NULL && server_first != NULL, NULL);
	if (s->step != 1) {
		*err = X2_SCRAM_ERR_STATE;
		return NULL;
	}
	if (!is_printable(server_first, TRUE))
		return NULL;

	f = g_strsplit(server_first, ",", -1);
	if (g_strv_length(f) < 3) {
		if (f[0] != NULL && g_str_has_prefix(f[0], "m="))
			*err = X2_SCRAM_ERR_EXTENSION;
		goto done;
	}
	if (g_str_has_prefix(f[0], "m=")) {
		*err = X2_SCRAM_ERR_EXTENSION;
		goto done;
	}
	if (!g_str_has_prefix(f[0], "r=") || !g_str_has_prefix(f[1], "s=") ||
	    !g_str_has_prefix(f[2], "i=") || !extensions_ok(f + 3, "rsi"))
		goto done;

	/* The server appends its part to our nonce (RFC 5802 5.1). */
	if (strlen(f[0] + 2) <= strlen(s->cnonce) ||
	    strncmp(f[0] + 2, s->cnonce, strlen(s->cnonce)) != 0) {
		*err = X2_SCRAM_ERR_NONCE;
		goto done;
	}
	salt = b64_decode(f[1] + 2, &salt_len);
	if (salt == NULL || salt_len == 0)
		goto done;
	if (!parse_iterations(f[2] + 2, &iterations, err))
		goto done;

	cbind = g_byte_array_new();
	g_byte_array_append(cbind, (const guint8 *)s->gs2_header,
	                    (guint)strlen(s->gs2_header));
	if (s->cb_data != NULL)
		g_byte_array_append(cbind, s->cb_data->data, s->cb_data->len);
	cbind64 = g_base64_encode(cbind->data, cbind->len);
	g_byte_array_unref(cbind);

	without_proof = g_strdup_printf("c=%s,r=%s", cbind64, f[0] + 2);
	g_free(cbind64);
	auth = g_strdup_printf("%s,%s,%s", s->client_first_bare, server_first,
	                       without_proof);

	hi(s, salt, salt_len, iterations, salted);
	hmac(s->ctype, salted, s->hlen, "Client Key", 10, client_key, s->hlen);
	hmac(s->ctype, salted, s->hlen, "Server Key", 10, server_key, s->hlen);
	hash(s, client_key, s->hlen, stored_key);
	hmac(s->ctype, stored_key, s->hlen, auth, strlen(auth), client_sig,
	     s->hlen);
	hmac(s->ctype, server_key, s->hlen, auth, strlen(auth), s->server_sig,
	     s->hlen);
	for (i = 0; i < s->hlen; i++)
		proof[i] = client_key[i] ^ client_sig[i];

	proof64 = g_base64_encode(proof, s->hlen);
	out = g_strdup_printf("%s,p=%s", without_proof, proof64);
	g_free(proof64);
	g_free(without_proof);
	g_free(auth);

	x2_scram_wipe(salted, sizeof(salted));
	x2_scram_wipe(client_key, sizeof(client_key));
	x2_scram_wipe(stored_key, sizeof(stored_key));
	x2_scram_wipe(client_sig, sizeof(client_sig));
	x2_scram_wipe(server_key, sizeof(server_key));
	x2_scram_wipe(proof, sizeof(proof));
	/* the password is no longer needed */
	x2_scram_wipe(s->password, strlen(s->password));
	s->step = 2;
	*err = X2_SCRAM_OK;

done:
	g_free(salt);
	g_strfreev(f);
	return out;
}

gboolean
x2_scram_verify_server_final(X2Scram *s, const char *server_final,
                             X2ScramError *err, char **server_error)
{
	X2ScramError dummy;
	char **f;
	guint8 *sig;
	gsize len = 0;
	gboolean ok = FALSE;

	if (err == NULL)
		err = &dummy;
	*err = X2_SCRAM_ERR_SYNTAX;
	if (server_error != NULL)
		*server_error = NULL;
	g_return_val_if_fail(s != NULL && server_final != NULL, FALSE);
	if (s->step != 2) {
		*err = X2_SCRAM_ERR_STATE;
		return FALSE;
	}
	if (!is_printable(server_final, TRUE))
		return FALSE;

	f = g_strsplit(server_final, ",", -1);
	if (f[0] == NULL) {
		g_strfreev(f);
		return FALSE;
	}
	if (g_str_has_prefix(f[0], "e=") && f[0][2] != '\0') {
		*err = X2_SCRAM_ERR_SERVER;
		if (server_error != NULL)
			*server_error = g_strdup(f[0] + 2);
		g_strfreev(f);
		return FALSE;
	}
	if (!g_str_has_prefix(f[0], "v=") || !extensions_ok(f + 1, "ve")) {
		g_strfreev(f);
		return FALSE;
	}
	sig = b64_decode(f[0] + 2, &len);
	if (sig != NULL && len == s->hlen) {
		if (x2_scram_equal(sig, s->server_sig, s->hlen)) {
			ok = TRUE;
			*err = X2_SCRAM_OK;
			s->verified = TRUE;
			s->step = 3;
		} else {
			*err = X2_SCRAM_ERR_VERIFIER;
		}
	}
	g_free(sig);
	g_strfreev(f);
	return ok;
}

gboolean
x2_scram_verified(const X2Scram *s)
{
	return s != NULL && s->verified;
}
