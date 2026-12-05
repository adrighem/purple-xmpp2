/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file certbind.h tls-server-end-point channel binding (pure logic)
 *
 * RFC 5929 4.1: the binding is the hash of the server certificate (DER),
 * with the hash of the certificate's signature algorithm, SHA-256 when that
 * is MD5 or SHA-1.  Only algorithms with a fixed hash are handled (RSA
 * PKCS#1 v1.5, ECDSA, DSA with MD5/SHA-1/SHA-256/SHA-384/SHA-512); RSA-PSS,
 * EdDSA and anything else yield no binding, and the caller then does not
 * offer channel binding at all.  A minimal, bounds-checked DER walk reads
 * only Certificate.signatureAlgorithm.algorithm.
 */
#ifndef XMPP2_CORE_CERTBIND_H_
#define XMPP2_CORE_CERTBIND_H_

#include <glib.h>

/**
 * Decodes the first "CERTIFICATE" block of a PEM text.  Returns the DER
 * (g_free()) and its length, or NULL.
 */
guint8 *x2_cb_pem_to_der(const char *pem, gsize *der_len);

/**
 * The tls-server-end-point binding of a DER certificate: a newly allocated
 * hash in @a out (g_free()) and its length.  FALSE for a malformed
 * certificate or an unsupported signature algorithm.
 */
gboolean x2_cb_tls_server_end_point(const guint8 *der, gsize der_len,
                                    guint8 **out, gsize *out_len);

#endif /* XMPP2_CORE_CERTBIND_H_ */
