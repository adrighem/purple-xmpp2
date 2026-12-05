#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# SASL SCRAM (PLAN M14.13) against Prosody 13 over STARTTLS. Channel
# binding needs the peer certificate from libpurple's SSL plugin: the GnuTLS
# plugin gives it, the NSS plugin (Debian, Ubuntu) does not, so the expected
# mechanism depends on what the first login reports ("can bind: yes|no").
# 1. default profile (SHA-1 keys, tls-server-end-point offered through
#    XEP-0440): SCRAM-SHA-1-PLUS with p=tls-server-end-point, or without a
#    usable certificate SCRAM-SHA-1 with gs2 flag "n" (the server lists
#    -PLUS); server signature verified;
# 2. profile "sha1" (SHA-256 keys): SCRAM-SHA-256(-PLUS) likewise;
# 3. profile "sha1,cb" (no tls-server-end-point; Prosody still lists -PLUS
#    for tls-exporter): SCRAM-SHA-256, gs2 flag "n";
# 4. a wrong password fails the login.
# Asserts on xmpp2-sasl debug lines, so it needs PRPL=prpl-xmpp2.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: test_scram needs PRPL=prpl-xmpp2"
	exit 77
fi
test_init scram

# 1. SHA-1 keys; find out whether this libpurple can bind.
run_harness alice <<SCRIPT
connect 30
expect-debug cat=xmpp2-sasl text=server signature verified
dump-debug
SCRIPT
if grep -q "can bind: yes" "$H_OUT"; then
	SHA1_MECH="SCRAM-SHA-1-PLUS, gs2 p=tls-server-end-point"
	SHA256_MECH="SCRAM-SHA-256-PLUS, gs2 p=tls-server-end-point"
else
	grep -q "can bind: no, server offers tls-server-end-point: yes" "$H_OUT" ||
		fail "no channel binding diagnostics"
	echo "NOTE: the SSL plugin gives no peer certificate: no -PLUS"
	SHA1_MECH="SCRAM-SHA-1, gs2 n"
	SHA256_MECH="SCRAM-SHA-256, gs2 n"
fi
grep -q "mechanism $SHA1_MECH\$" "$H_OUT" || fail "expected $SHA1_MECH"
pass "SHA-1 keys: $SHA1_MECH"

# 2. SHA-256 keys.
XMPP2_SERVER_PROFILE=sha1 start_server
run_harness alice <<SCRIPT
connect 30
expect-debug cat=xmpp2-sasl text=mechanism $SHA256_MECH
expect-debug cat=xmpp2-sasl text=server signature verified
SCRIPT
pass "SHA-256 keys: $SHA256_MECH"

# 3. No tls-server-end-point: no -PLUS, flag n (the server lists -PLUS).
XMPP2_SERVER_PROFILE=sha1,cb start_server
run_harness alice <<SCRIPT
connect 30
expect-debug cat=xmpp2-sasl text=mechanism SCRAM-SHA-256, gs2 n
expect-debug cat=xmpp2-sasl text=server signature verified
SCRIPT
pass "SCRAM-SHA-256 without a usable binding"

# 4. Wrong password: no sign-on (the later --password wins).
printf 'connect 15\n' >"$WORK/wrong.script"
if harness alice "$WORK/wrong.script" --password wrong-password \
	>"$WORK/wrong.out" 2>&1; then
	fail "signed on with a wrong password"
fi
pass "wrong password refused"
