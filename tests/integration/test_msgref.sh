#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# M14: messages that refer to other messages: reactions (XEP-0444) here, more
# sections below as the features land. Run:
#   PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_msgref.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
[[ "$PRPL" == "prpl-xmpp2" ]] || { echo "SKIP: needs PRPL=prpl-xmpp2"; exit 77; }
test_init msgref

HUSERDIR="$WORK/alice-userdir"
HLOG=txt
export HUSERDIR HLOG

NS_R="urn:xmpp:reactions:0"
ROOM="m14room@conference.localhost"
THUMB="👍"
PARTY="🎉"

# 1. Reactions from a contact: shown as a system line quoting the message,
# replaced by a new set, silent for a repeat, taken back by an empty set.
peer_bg "$WORK/bob.log" bob --stay 40 --do "sleep 8" \
	--do "raw <message to='alice@localhost' type='chat' id='ref1'><body>hello-ref</body></message>" \
	--do "sleep 1" \
	--do "raw <message to='alice@localhost' type='chat' id='rx1'><reactions xmlns='$NS_R' id='ref1'><reaction>$THUMB</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='rx2'><reactions xmlns='$NS_R' id='ref1'><reaction>$THUMB</reaction><reaction>$PARTY</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='rx3'><reactions xmlns='$NS_R' id='ref1'><reaction>$PARTY</reaction><reaction>$THUMB</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='rx4'><reactions xmlns='$NS_R' id='ref1'/><store xmlns='urn:xmpp:hints'/></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='rx5'><reactions xmlns='$NS_R' id='unknown-id'><reaction>$THUMB</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>"
run_harness alice <<SCRIPT
connect 30
expect-ev timeout=25 kind=recv conv=bob@localhost texteq=hello-ref
expect-next kind=system conv=bob@localhost text=reacted $THUMB to: “hello-ref”
expect-next kind=system conv=bob@localhost text=reacted $THUMB$PARTY to: “hello-ref”
expect-next kind=system conv=bob@localhost text=removed their reactions to: “hello-ref”
expect-next kind=system conv=bob@localhost text=reacted $THUMB to a message
sleep 2
count-ev kind=system conv=bob@localhost n=4 text=reaction
no-ev kind=recv text=reacted
logcount bob@localhost removed their reactions 1
disconnect
SCRIPT
pass "reaction shown with quote, replaced, repeat silent, removal, unknown id"

# 2. /react: the peer gets a <reactions> with the id of its message; the
# line is written locally; caps advertise the namespace.
peer_bg "$WORK/bob2.log" bob --stay 40 --do "sleep 6" \
	--do "raw <message to='alice@localhost' type='chat' id='fix1'><body>react-me</body></message>" \
	--do "expect-stanza (?s)<reactions[^>]* id=['\"]fix1['\"][^>]*>.*<reaction>$THUMB</reaction>" \
	--do "expect-stanza (?s)<reactions[^>]* id=['\"]fix1['\"][^>]*>.*<reaction>$PARTY</reaction>.*<reaction>$THUMB</reaction>" \
	--do "expect-stanza (?s)<reactions[^>]* id=['\"]fix1['\"][^>]*(/>|></reactions>)" \
	--do "disco alice@localhost/harness" \
	--do "sleep 2"
BOB_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
expect-ev timeout=25 kind=recv conv=bob@localhost texteq=react-me
cmd bob@localhost react $THUMB
sleep 1
cmd bob@localhost react $PARTY $THUMB
sleep 1
cmd bob@localhost react
sleep 3
expect-ev kind=system conv=bob@localhost text=You reacted $THUMB to: “react-me”
expect-ev kind=system conv=bob@localhost text=You removed your reactions to: “react-me”
disconnect
SCRIPT
wait "$BOB_PID" || { cat "$WORK/bob2.log" >&2; fail "peer did not see the reactions of /react"; }
grep -q "PEER-FEATURE $NS_R" "$WORK/bob2.log" || fail "caps lack $NS_R"
pass "/react sends <reactions id=...>, shows the line, caps advertise $NS_R"

# 3. Reactions that arrived while alice was offline show once (offline
# store or MAM, then the other one as a duplicate).
peer bob --do "raw <message to='alice@localhost' type='chat' id='off1'><body>off-ref</body></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='offr1'><reactions xmlns='$NS_R' id='off1'><reaction>$PARTY</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>" \
	>"$WORK/offline.log" 2>&1
run_harness alice <<SCRIPT
connect 30
expect-ev timeout=20 kind=recv conv=bob@localhost texteq=off-ref
expect-ev timeout=20 kind=system conv=bob@localhost text=reacted $PARTY to: “off-ref”
sleep 3
count-ev kind=system n=1 text=reacted $PARTY to: “off-ref”
disconnect
SCRIPT
pass "offline/MAM-delivered reaction shown once"

# 4. Room: a reaction names the stanza-id the room stamped; /react in the
# room uses the same id.
peer_bg "$WORK/rbob.log" bob --stay 40 --do "join $ROOM bobnick" \
	--do "sleep 12" \
	--do "groupsend $ROOM room-orig" \
	--do "bind S1 (?s)<body>room-orig</body>.*?<stanza-id[^>]* id=['\"]([^'\"]+)['\"]" \
	--do "raw <message to='$ROOM' type='groupchat' id='gx1'><body>bobnick reacted</body><reactions xmlns='$NS_R' id='\${S1}'><reaction>$THUMB</reaction></reactions></message>" \
	--do "expect-stanza (?s)<reactions[^>]* id=['\"]\${S1}['\"][^>]*>.*<reaction>$PARTY</reaction>"
RBOB_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
join $ROOM alicenick
expect-ev timeout=25 kind=recv ctype=chat text=room-orig
expect-ev timeout=15 kind=system ctype=chat text=bobnick reacted $THUMB to: “room-orig”
no-ev kind=recv ctype=chat text=bobnick reacted
cmd $ROOM react $PARTY
expect-ev timeout=10 kind=system ctype=chat text=alicenick reacted $PARTY to: “room-orig”
leave $ROOM
disconnect
SCRIPT
wait "$RBOB_PID" || { cat "$WORK/rbob.log" >&2; fail "peer did not see the room reaction of /react"; }
pass "room reaction by stanza-id, /react in a room"
