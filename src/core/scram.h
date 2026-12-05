/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file scram.h SASL SCRAM client, RFC 5802 / RFC 7677 (pure logic)
 *
 * SCRAM-SHA-1 and SCRAM-SHA-256, with or without channel binding (the
 * caller supplies the GS2 flag and the binding data).  Strict parsing of
 * the server messages, nonce check, iteration count bounds, constant-time
 * verifier comparison, secrets wiped on free (ARCHITECTURE 7.22, 8).
 * Usernames and passwords come in already SASLprep'ed; the username is
 * escaped ("=" and ",") here.
 */
#ifndef XMPP2_CORE_SCRAM_H_
#define XMPP2_CORE_SCRAM_H_

#include <glib.h>

/** RFC 7677 4: the iteration count SHOULD be at least 4096; we require it. */
#define X2_SCRAM_MIN_ITERATIONS 4096
/** Upper bound: a hostile server must not make the client spin for long. */
#define X2_SCRAM_MAX_ITERATIONS 1000000

typedef enum {
	X2_SCRAM_SHA1,
	X2_SCRAM_SHA256
} X2ScramHash;

typedef enum {
	X2_SCRAM_CB_NONE,       /* "n": client does not support binding */
	X2_SCRAM_CB_NOT_OFFERED,/* "y": client supports it, server did not offer */
	X2_SCRAM_CB_USED        /* "p=<type>": binding data included */
} X2ScramCb;

typedef enum {
	X2_SCRAM_OK = 0,
	X2_SCRAM_ERR_SYNTAX,     /* malformed or unexpected attribute */
	X2_SCRAM_ERR_EXTENSION,  /* mandatory extension (m=) we do not know */
	X2_SCRAM_ERR_NONCE,      /* nonce does not extend ours */
	X2_SCRAM_ERR_ITERATIONS, /* below the minimum or above the maximum */
	X2_SCRAM_ERR_SERVER,     /* server-final carried e= */
	X2_SCRAM_ERR_VERIFIER,   /* server signature mismatch */
	X2_SCRAM_ERR_STATE       /* message out of order */
} X2ScramError;

typedef struct _X2Scram X2Scram;

/**
 * New exchange.  @a cnonce: printable client nonce without ",", at least
 * 16 characters (random from the caller).  @a cb_type and @a cb_data only
 * for X2_SCRAM_CB_USED (e.g. "tls-server-end-point" and the certificate
 * hash).  NULL on bad arguments.
 */
X2Scram *x2_scram_new(X2ScramHash hash, const char *username,
                      const char *password, const char *cnonce,
                      X2ScramCb cb, const char *cb_type,
                      const guint8 *cb_data, gsize cb_len);

/** Wipes the password and every derived key, then frees. NULL is fine. */
void x2_scram_free(X2Scram *s);

/** The client-first-message including the GS2 header (newly allocated). */
char *x2_scram_client_first(X2Scram *s);

/**
 * Parses the server-first-message and returns the client-final-message
 * (newly allocated), or NULL with @a err set.
 */
char *x2_scram_client_final(X2Scram *s, const char *server_first,
                            X2ScramError *err);

/**
 * Checks the server-final-message ("v=..."): TRUE only if the server
 * signature matches (constant-time).  On "e=..." @a err is
 * X2_SCRAM_ERR_SERVER and @a server_error (if not NULL) gets the value.
 */
gboolean x2_scram_verify_server_final(X2Scram *s, const char *server_final,
                                      X2ScramError *err,
                                      char **server_error);

/** TRUE once x2_scram_verify_server_final() succeeded. */
gboolean x2_scram_verified(const X2Scram *s);

/** Constant-time equality of two buffers of the same length. */
gboolean x2_scram_equal(const guint8 *a, const guint8 *b, gsize len);

/** Overwrites @a len bytes so the compiler cannot drop it. */
void x2_scram_wipe(gpointer p, gsize len);

/** Short English text for an error, for logs. */
const char *x2_scram_strerror(X2ScramError err);

#endif /* XMPP2_CORE_SCRAM_H_ */
