#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# XEP-0368 direct TLS via SRV (PLAN M14.12). No connect server is set, so the
# directtls module resolves; the SRV answers come from the XMPP2_TEST_SRV
# test hook (Prosody listens for direct TLS on XMPP_C2S_TLS_PORT):
# 1. direct TLS preferred at equal priority, signed on over TLS;
# 2. a dead direct TLS target falls back to the next (STARTTLS) target;
# 3. a failed TLS handshake (direct TLS to the plain port) falls back too;
# 4. the certificate is checked against the XMPP domain, not the SRV target;
# 5. with the option off the module stays out of the way;
# 6. a XEP-0198 resumption reconnects through the same direct TLS target.
# Needs PRPL=prpl-xmpp2 and -DXMPP2_TEST_HOOKS=ON.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: test_directtls needs PRPL=prpl-xmpp2"
	exit 77
fi
test_hooks_enabled || { echo "SKIP: SRV override needs -DXMPP2_TEST_HOOKS=ON"; exit 77; }
test_init directtls

TLS="$XMPP_C2S_TLS_PORT"
PLAIN="$XMPP_C2S_PORT"
# A loopback port nobody listens on (bound and released right away).
DEAD="$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')"
NOSRV=(--pref "s:connect_server=")

# 1. Direct TLS wins the tie.
XMPP2_TEST_SRV="tcp:localhost:$PLAIN:10:0,tls:localhost:$TLS:10:0" \
	run_harness alice "${NOSRV[@]}" <<SCRIPT
connect 30
expect-debug cat=xmpp2-directtls text=1 direct TLS and 1 STARTTLS records, 2 targets
expect-debug cat=xmpp2-directtls text=connected to localhost:$TLS (direct TLS)
no-debug cat=xmpp2-directtls timeout=1 text=(STARTTLS)
SCRIPT
pass "direct TLS preferred and used"

# 2. Dead direct TLS target: next target.
XMPP2_TEST_SRV="tls:localhost:$DEAD:0:0,tcp:localhost:$PLAIN:5:0" \
	run_harness alice "${NOSRV[@]}" <<SCRIPT
connect 30
expect-debug cat=xmpp2-directtls text=connect to localhost:$DEAD failed
expect-debug cat=xmpp2-directtls text=connected to localhost:$PLAIN (STARTTLS)
SCRIPT
pass "dead target falls back"

# 3. TLS handshake against the plain c2s port fails: next target.
XMPP2_TEST_SRV="tls:localhost:$PLAIN:0:0,tcp:localhost:$PLAIN:5:0" \
	run_harness alice "${NOSRV[@]}" <<SCRIPT
connect 30
expect-debug cat=xmpp2-directtls text=direct TLS to localhost:$PLAIN failed
expect-debug cat=xmpp2-directtls text=connected to localhost:$PLAIN (STARTTLS)
SCRIPT
pass "failed handshake falls back"

# 4. SRV target by address: the certificate (CN localhost) still verifies,
# the check is against the domain.
XMPP2_TEST_SRV="tls:127.0.0.1:$TLS:0:0" \
	run_harness alice "${NOSRV[@]}" <<SCRIPT
connect 30
expect-debug cat=xmpp2-directtls text=connected to 127.0.0.1:$TLS (direct TLS)
SCRIPT
pass "certificate checked against the domain"

# 5. Option off: inherited SRV path (no records for localhost), domain:port.
XMPP2_TEST_SRV="tls:localhost:$TLS:0:0" \
	run_harness alice "${NOSRV[@]}" --pref b:direct_tls_srv=0 <<SCRIPT
connect 30
no-debug cat=xmpp2-directtls timeout=1 text=trying
SCRIPT
pass "option off leaves the inherited path"

# 6. Resumption: the port option points at the direct TLS port, so `drop`
# hits that socket; the resumed stream comes back over direct TLS.
XMPP2_TEST_SRV="tls:localhost:$TLS:0:0" \
	run_harness alice "${NOSRV[@]}" --port "$TLS" <<SCRIPT
connect 30
expect-debug cat=xmpp2-sm text=resume=1
clear-debug
drop
expect-debug cat=xmpp2-sm timeout=30 text=resumed previd
expect-debug cat=xmpp2-directtls text=connected to localhost:$TLS (direct TLS)
SCRIPT
pass "resumption reconnects over direct TLS"
