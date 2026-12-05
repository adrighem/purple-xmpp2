#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
# M14.9: spam reporting with blocking (XEP-0377 + XEP-0191). Run with:
#   PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_spam.sh
# The harness (alice) reports bob (buddy menu) and carol (/spam); a second
# alice resource reads the server's blocklist back. The test server
# advertises urn:xmpp:reporting:1 through tests/server/mod_spam_reporting_stub.lua
# unless the profile "spam_reporting_stub" switches it off (step 3).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"

if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: spam reporting is an xmpp2 feature (PRPL=$PRPL)"
	exit 77
fi
test_init spam

BLOCKLIST="<iq type='get' id='bl1'><blocklist xmlns='urn:xmpp:blocking'/></iq>"
# blocked JID: the server's blocklist of alice, read by a second resource
blocklist() {
	PEER_RESOURCE=phone run_peer alice --do "raw $BLOCKLIST" \
		--do "sleep 1" --do "expect-stanza <item[^>]*jid=.$1."
}

# 1. Buddy menu: "Report Spam and Block" asks first, cancel does nothing,
# confirm sends one block with a report carrying the last stanza-id.
run_peer bob --do "send alice@localhost hello" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
buddy-add bob@localhost
wait hello 20
menu bob@localhost
menu bob@localhost Report Spam and Block
answer 1
sleep 1
no-debug timeout=1 cat=xmpp2-spam text=blocked bob@localhost
menu bob@localhost Report Spam and Block
answer 0
expect-debug cat=xmpp2-spam text=blocked bob@localhost, report=1
sleep 2
disconnect
SCRIPT
grep -qx "MENU Report Spam and Block" "$H_OUT" || fail "no spam entry in the buddy menu"
grep -q "REQUEST Report bob@localhost as spam and block them?" "$H_OUT" ||
	fail "no confirmation request"
grep -Eq "blocked bob@localhost, report=1 stanza-id=[0-9a-f-]{36}" "$H_ERR" ||
	{ grep xmpp2-spam "$H_ERR" >&2 || true; fail "report without the last stanza-id"; }
grep -q "urn:xmpp:reporting:spam" "$H_ERR" || fail "no spam report on the wire"
[[ "$(grep -c "<block xmlns='urn:xmpp:blocking'>" "$H_ERR")" -ge 1 ]] ||
	fail "no <block/> sent"
blocklist bob@localhost >/dev/null || fail "bob is not on the server blocklist"
run_peer bob --do "send alice@localhost again" >/dev/null
out="$(PEER_RESOURCE=phone run_peer alice --do "mam bob@localhost")"
grep -q "PEER-MAM bob@localhost.* hello" <<<"$out" ||
	{ echo "$out"; fail "the message before the block is not archived"; }
grep -q "again" <<<"$out" &&
	{ echo "$out"; fail "a blocked contact's message reached the archive"; }
pass "buddy menu: confirm, block with report and stanza-id, server blocks"

# 2. /spam in the conversation of a stranger: canceled once, then confirmed.
run_peer carol --do "send alice@localhost buy-now" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
wait buy-now 20
cmd carol@localhost spam
answer 1
sleep 1
no-debug timeout=1 cat=xmpp2-spam text=blocked carol@localhost
cmd carol@localhost spam
answer 0
expect-debug cat=xmpp2-spam text=blocked carol@localhost, report=1
expect-ev kind=system text=Reported as spam and blocked.
sleep 2
disconnect
SCRIPT
blocklist carol@localhost >/dev/null || fail "carol is not on the server blocklist"
pass "/spam works for a stranger's conversation"

# 3. A server without urn:xmpp:reporting:1 gets a plain block.
XMPP2_SERVER_PROFILE=spam_reporting_stub start_server
run_peer bob --do "send alice@localhost hello2" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
buddy-add bob@localhost
wait hello2 20
menu bob@localhost Block as Spam
answer 0
expect-debug cat=xmpp2-spam text=blocked bob@localhost, report=0
sleep 2
disconnect
SCRIPT
grep -qx "MENU Block as Spam" "$H_OUT" || fail "no plain block entry"
grep -q "REQUEST Block bob@localhost as spam?" "$H_OUT" || fail "no confirmation request"
grep -q "urn:xmpp:reporting" "$H_ERR" && fail "a report was sent to a server without support"
blocklist bob@localhost >/dev/null || fail "bob is not on the server blocklist"
pass "no report without server support: plain block"

# 4. /spam is refused for what is not a person: the conversation of a private
# message to a room occupant (named room@service/nick, so its bare JID is
# the room) and our own account. Nothing is asked and no block is sent.
refused_spam() { # SCRIPT-BODY: the harness must fail the command
	local script="$WORK/spam4-$1.script" out="$WORK/spam4-$1.out"
	cat >"$script"
	if harness alice "$script" --debug >"$out" 2>"$WORK/spam4-$1.err"; then
		cat "$out"
		fail "/spam was accepted ($1)"
	fi
	grep -q "Cannot report this conversation" "$out" "$WORK/spam4-$1.err" ||
		{ cat "$out"; fail "no refusal of /spam ($1)"; }
	grep -q "^REQUEST" "$out" && fail "a confirmation was asked ($1)"
	grep -q "<block xmlns='urn:xmpp:blocking'>" "$WORK/spam4-$1.err" &&
		fail "a block was sent ($1)"
	return 0
}
SPAMROOM=spamroom@conference.localhost
peer_bg "$WORK/bob4.log" bob --stay 40 --do "join $SPAMROOM bobnick" --do "sleep 30"
refused_spam pm <<SCRIPT
connect 30
join $SPAMROOM alicenick
sleep 4
send $SPAMROOM/bobnick hello-pm
sleep 1
cmd $SPAMROOM/bobnick spam
SCRIPT
refused_spam self <<SCRIPT
connect 30
cmd alice@localhost spam
SCRIPT
if PEER_RESOURCE=phone peer alice --do "raw $BLOCKLIST" --do "sleep 1" \
	--do "expect-stanza <item[^>]*jid=.$SPAMROOM." >/dev/null 2>&1; then
	fail "the room is on the server blocklist"
fi
pass "/spam refuses a room (private message conversation) and our own account"
