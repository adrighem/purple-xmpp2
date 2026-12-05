/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file msg_order.c Which messages must keep their place in the archive order
 */
#include "msg_order.h"
#include "msgref_parse.h"

gboolean
x2_msg_keeps_order(const xmlnode *message)
{
	return x2_msgref_is_reference(message);
}
