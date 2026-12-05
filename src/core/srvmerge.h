/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file srvmerge.h XEP-0368 connection target order (pure logic)
 *
 * Merges the answers of the _xmpps-client._tcp (direct TLS) and the
 * _xmpp-client._tcp (STARTTLS) SRV lookups into one list of targets to try
 * in order.  Each input list is already in RFC 2782 order (the resolver
 * sorts by priority and shuffles by weight within a priority); the merge
 * keeps that order and interleaves by priority, direct TLS first at equal
 * priority (XEP-0368 section 3).
 */
#ifndef XMPP2_CORE_SRVMERGE_H_
#define XMPP2_CORE_SRVMERGE_H_

#include <glib.h>

typedef struct {
	char *host;
	guint16 port;
	guint16 priority;
	guint16 weight;
	gboolean direct_tls;
} X2SrvTarget;

/**
 * Merges @a tls (direct TLS answers) and @a plain (STARTTLS answers).
 * Records with an empty target, the root target "." (RFC 2782: service
 * not offered) or port 0 are dropped.  Returns a GPtrArray of newly
 * allocated X2SrvTarget (free with g_ptr_array_unref()); the direct_tls
 * flag of the inputs is ignored and set from the list they came from.
 */
GPtrArray *x2_srv_merge(const X2SrvTarget *tls, gsize n_tls,
                        const X2SrvTarget *plain, gsize n_plain);

/** Frees one X2SrvTarget (the element free function of the array). */
void x2_srv_target_free(gpointer target);

/**
 * Parses a test override of the SRV answers (XMPP2_TEST_SRV, test hooks
 * only): comma separated "tls|tcp:HOST:PORT:PRIORITY:WEIGHT" items, e.g.
 * "tls:localhost:5223:0:0,tcp:localhost:5222:0:0".  Appends to @a tls and
 * @a plain (arrays of X2SrvTarget, element size sizeof(X2SrvTarget)).
 * Returns FALSE (and appends nothing) on any malformed item.
 */
gboolean x2_srv_parse_override(const char *spec, GArray *tls, GArray *plain);

#endif /* XMPP2_CORE_SRVMERGE_H_ */
