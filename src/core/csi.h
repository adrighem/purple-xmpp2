/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file csi.h XEP-0352 client state indication decisions (pure logic)
 *
 * Which state to tell the server, and when.  A new session starts active
 * on the server (XEP-0352 3), so nothing is sent until the user is away or
 * idle.  The state belongs to the session and survives a XEP-0198
 * resumption, but the client cannot know whether the server kept it, so
 * the first decision on a resumed stream re-asserts the wanted state
 * (both elements are idempotent).
 */
#ifndef XMPP2_CORE_CSI_H_
#define XMPP2_CORE_CSI_H_

#include <glib.h>

#include "xmlnode.h"

#define X2_NS_CSI "urn:xmpp:csi:0"

typedef enum {
	X2_CSI_NONE = 0,   /* nothing sent yet in this session / send nothing */
	X2_CSI_ACTIVE,
	X2_CSI_INACTIVE
} X2CsiState;

/**
 * Does this <stream:features/> offer client state indication, from a source
 * we may believe?  The features before TLS (they list `starttls`) and
 * before authentication (they list `mechanisms`) are not protected, or not
 * from the authenticated server yet: only the features after both count, so
 * a man in the middle cannot make us send nonzas the server does not know.
 */
gboolean x2_csi_features_offer(const xmlnode *features);

/** The state the user's presence asks for: inactive when idle or away. */
X2CsiState x2_csi_wanted(gboolean idle, gboolean away);

/**
 * What to send now.  @a last: the last state sent in this session
 * (X2_CSI_NONE if none); @a new_stream: the stream changed since then (a
 * resumption).  Returns X2_CSI_NONE when nothing needs to be sent.
 */
X2CsiState x2_csi_decide(X2CsiState last, gboolean new_stream,
                         X2CsiState wanted);

/** The nonza for a state, or NULL for X2_CSI_NONE. */
const char *x2_csi_element(X2CsiState state);

#endif /* XMPP2_CORE_CSI_H_ */
