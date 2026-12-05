#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# XEP-0352 client state indication (PLAN M14.14) against Prosody 13
# (mod_csi_simple):
# 1. away sends <inactive/>, available sends <active/>; the server session
#    shows the state (prosodyctl shell);
# 2. idle and extended away do the same; no duplicate sends;
# 3. after a XEP-0198 resumption the inactive state is re-asserted;
# 4. with the account option off nothing is sent.
# Asserts on xmpp2-csi debug lines, so it needs PRPL=prpl-xmpp2.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: test_csi needs PRPL=prpl-xmpp2"
	exit 77
fi
test_init csi

CONTAINER="${XMPP2_TEST_CONTAINER:-xmpp2-test-prosody}"

# The CSI state Prosody keeps for alice/harness ("csi=inactive" ...).
server_csi() {
	podman exec "$CONTAINER" prosodyctl shell \
		"> (function() for _, s in pairs(prosody.full_sessions) do if s.username == 'alice' and s.resource == 'harness' then return 'csi=' .. tostring(s.state) end end return 'csi=none' end)()" \
		2>&1
}

# 1-3 in one session; the shell checks the server side meanwhile.
cat >"$WORK/csi.script" <<SCRIPT
connect 30
expect-debug cat=xmpp2-csi text=server offers client state indication
no-debug cat=xmpp2-csi timeout=2 text=sent
status away
expect-debug cat=xmpp2-csi text=sent inactive
sleep 8
status available
expect-debug cat=xmpp2-csi text=sent active
sleep 8
clear-debug
idle 600
expect-debug cat=xmpp2-csi text=sent inactive
status extended_away
status away
sleep 1
count-debug cat=xmpp2-csi n=1 text=sent inactive
idle 0
status available
expect-debug cat=xmpp2-csi text=sent active
clear-debug
status away
expect-debug cat=xmpp2-csi text=sent inactive
drop
expect-debug cat=xmpp2-sm timeout=30 text=resumed previd
expect-debug cat=xmpp2-csi timeout=10 text=sent inactive (resumed stream)
SCRIPT
harness alice "$WORK/csi.script" --debug >"$WORK/csi.out" 2>"$WORK/csi.err" &
HPID=$!

wait_for_line "$WORK/csi.err" "sent inactive" 60 || { cat "$WORK/csi.out"; fail "no <inactive/>"; }
sleep 2
# mod_csi_simple: "flushing" is inactive mode right after a (pseudo) flush
server_csi | grep -Eq "csi=(inactive|flushing)" || { server_csi; fail "server does not show inactive"; }
wait_for_line "$WORK/csi.err" "sent active" 30 || { cat "$WORK/csi.out"; fail "no <active/>"; }
sleep 2
server_csi | grep -q "csi=active" || { server_csi; fail "server does not show active"; }
if ! wait "$HPID"; then
	cat "$WORK/csi.out"
	grep -E "xmpp2-(csi|sm)" "$WORK/csi.err" | tail -20 >&2
	fail "csi session script failed"
fi
cat "$WORK/csi.out"
pass "inactive/active follow away, idle and extended away; re-asserted after resumption"

# 4. Option off.
run_harness alice --pref b:csi=0 <<SCRIPT
connect 30
status away
no-debug cat=xmpp2-csi timeout=3 text=sent
SCRIPT
pass "option off sends nothing"
