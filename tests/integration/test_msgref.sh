#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# M14.4 to M14.7: messages that refer to other messages: reactions (XEP-0444) here, more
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
count-ev kind=system conv=bob@localhost n=4 text=bob@localhost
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

# ---- XEP-0424 retraction, XEP-0425 moderation ----
NS_T="urn:xmpp:message-retract:1"
NS_M="urn:xmpp:message-moderate:1"
FB="<fallback xmlns='urn:xmpp:fallback:0' for='$NS_T'/><body>/me retracted a previous message, but it's unsupported by your client.</body>"

# 5. Retraction by the author: a notice instead of a deleted line, the
# fallback body is not shown.
peer_bg "$WORK/bob3.log" bob --stay 40 --do "sleep 8" \
	--do "raw <message to='alice@localhost' type='chat' id='rt1'><body>oops-1</body></message>" \
	--do "sleep 1" \
	--do "raw <message to='alice@localhost' type='chat' id='rt2'><retract xmlns='$NS_T' id='rt1'/>$FB<store xmlns='urn:xmpp:hints'/></message>"
run_harness alice <<SCRIPT
connect 30
expect-ev timeout=25 kind=recv conv=bob@localhost texteq=oops-1
expect-ev timeout=10 kind=system conv=bob@localhost text=retracted a message: “oops-1”
sleep 2
no-ev kind=recv text=unsupported by your client
count-ev kind=system n=1 text=retracted a message
logcount bob@localhost retracted a message 1
disconnect
SCRIPT
pass "retraction shown as a notice, fallback body hidden"

# 6. /retract: the peer gets <retract id=...> with the id of our last
# message, fallback body included, caps advertise the namespaces.
peer_bg "$WORK/bob4.log" bob --stay 40 \
	--do "bind M1 (?s)<message[^>]* id=['\"]([^'\"]+)['\"][^>]*>(?:(?!</message>).)*<body>mine-1</body>" \
	--do "expect-stanza (?s)<retract[^>]* id=['\"]\${M1}['\"].*unsupported by your client" \
	--do "disco alice@localhost/harness" \
	--do "sleep 2"
BOB_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
send bob@localhost mine-1
sleep 1
cmd bob@localhost retract
sleep 3
expect-ev kind=system conv=bob@localhost text=You retracted a message: “mine-1”
disconnect
SCRIPT
wait "$BOB_PID" || { cat "$WORK/bob4.log" >&2; fail "peer did not see the retraction of /retract"; }
grep -q "PEER-FEATURE $NS_T" "$WORK/bob4.log" || fail "caps lack $NS_T"
grep -q "PEER-FEATURE urn:xmpp:fallback:0" "$WORK/bob4.log" || fail "caps lack fallback"
pass "/retract sends <retract id=...> with fallback, caps advertise $NS_T"

# 7. Room: the author retracts by the room's stanza-id, another occupant
# cannot, and an occupant cannot pass for the room (moderation is the room's
# own message, which the test server cannot be made to send: no
# mod_muc_moderate in the Debian package).
peer_bg "$WORK/rbob2.log" bob --stay 40 --do "join $ROOM bobnick" \
	--do "sleep 12" \
	--do "groupsend $ROOM room-oops" \
	--do "bind S2 (?s)<body>room-oops</body>.*?<stanza-id[^>]* id=['\"]([^'\"]+)['\"]" \
	--do "sleep 6" \
	--do "raw <message to='$ROOM' type='groupchat' id='gr1'><retract xmlns='$NS_T' id='\${S2}'/>$FB</message>"
peer_bg "$WORK/rcarol2.log" carol --stay 40 --do "join $ROOM carolnick" \
	--do "sleep 16" \
	--do "bind S2 (?s)<body>room-oops</body>.*?<stanza-id[^>]* id=['\"]([^'\"]+)['\"]" \
	--do "raw <message to='$ROOM' type='groupchat' id='cr1'><retract xmlns='$NS_T' id='\${S2}'/>$FB</message>" \
	--do "raw <message to='$ROOM' type='groupchat' id='cr2'><retract xmlns='$NS_T' id='\${S2}'><moderated xmlns='$NS_M' by='$ROOM/carolnick'/><reason>fake</reason></retract>$FB</message>"
run_harness alice <<SCRIPT
connect 30
join $ROOM alicenick
expect-ev timeout=25 kind=recv ctype=chat text=room-oops
expect-ev timeout=25 kind=system ctype=chat text=bobnick retracted a message: “room-oops”
no-ev kind=system ctype=chat text=carolnick retracted
no-ev kind=system ctype=chat text=removed by
no-ev kind=recv ctype=chat text=unsupported by your client
count-ev kind=system ctype=chat n=1 text=retracted a message
leave $ROOM
disconnect
SCRIPT
pass "room retraction by the author only, forged moderation ignored"

# ---- XEP-0461 replies ----
NS_RP="urn:xmpp:reply:0"
FBR="<fallback xmlns='urn:xmpp:fallback:0' for='$NS_RP'><body start='0' end='22'/></fallback>"

# 8. A reply with a fallback quote: the fallback is cut, one clean quote line
# of the referenced message precedes the text.
peer_bg "$WORK/bob5.log" bob --stay 40 --do "sleep 8" \
	--do "raw <message to='alice@localhost' type='chat' id='qp1'><body>q-orig</body></message>" \
	--do "sleep 1" \
	--do "raw <message to='alice@localhost' type='chat' id='qp2'><body>&gt; bob wrote:
&gt; q-orig
reply-body</body><reply xmlns='$NS_RP' id='qp1' to='bob@localhost'/>$FBR</message>"
run_harness alice <<SCRIPT
connect 30
expect-ev timeout=25 kind=recv conv=bob@localhost texteq=q-orig
expect-ev timeout=10 kind=recv conv=bob@localhost text=↪ bob@localhost: “q-orig”
expect-ev kind=recv conv=bob@localhost text=reply-body
sleep 1
no-ev kind=recv text=wrote:
count-ev kind=recv conv=bob@localhost n=2
disconnect
SCRIPT
pass "reply shows one clean quote line, the fallback quote is cut"

# ---- XEP-0421 occupant-id as the identity of a room reference ----
NS_OCC="urn:xmpp:occupant-id:0"

# 9. Only if the test server's room advertises occupant-id (Prosody 13 core
# has no muc_occupant_id module in every build; the section is skipped then):
# bob retracts his message after rejoining under another nick. The nick no
# longer matches, the occupant-id does.
peer bob --do "disco $ROOM" >"$WORK/roomdisco.log" 2>&1 || true
if grep -q "PEER-FEATURE $NS_OCC" "$WORK/roomdisco.log"; then
	peer_bg "$WORK/rbob3.log" bob --stay 50 --do "join $ROOM bobnick" \
		--do "sleep 12" \
		--do "groupsend $ROOM occ-oops" \
		--do "bind S3 (?s)<body>occ-oops</body>.*?<stanza-id[^>]* id=['\"]([^'\"]+)['\"]" \
		--do "sleep 4" \
		--do "leave $ROOM" \
		--do "sleep 1" \
		--do "join $ROOM bobnick2" \
		--do "sleep 1" \
		--do "raw <message to='$ROOM' type='groupchat' id='or1'><retract xmlns='$NS_T' id='\${S3}'/>$FB</message>"
	run_harness alice <<SCRIPT
connect 30
join $ROOM alicenick
expect-ev timeout=25 kind=recv ctype=chat text=occ-oops
expect-ev timeout=25 kind=system ctype=chat text=bobnick2 retracted a message: “occ-oops”
leave $ROOM
disconnect
SCRIPT
	pass "room retraction after a nick change is matched by occupant-id"
else
	echo "SKIP (section): the test room does not advertise $NS_OCC"
fi

# ---- consumed references and the privacy of the user ----

# 10. A stranger (not in the roster) cannot open a window with a reaction or
# a retraction: those messages are consumed before libpurple's privacy checks,
# so the notice is only written into a conversation that exists or, for a
# contact, may be created. A contact still gets the line.
peer_bg "$WORK/carol10.log" carol --stay 40 --do "sleep 8" \
	--do "raw <message to='alice@localhost' type='chat' id='sx1'><reactions xmlns='$NS_R' id='whatever'><reaction>$THUMB</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>" \
	--do "raw <message to='alice@localhost' type='chat' id='sx2'><retract xmlns='$NS_T' id='whatever'/>$FB<store xmlns='urn:xmpp:hints'/></message>"
peer_bg "$WORK/bob10.log" bob --stay 40 --do "sleep 12" \
	--do "raw <message to='alice@localhost' type='chat' id='sx3'><reactions xmlns='$NS_R' id='whatever'><reaction>$PARTY</reaction></reactions><store xmlns='urn:xmpp:hints'/></message>"
run_harness alice <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=30 kind=system conv=bob@localhost text=reacted $PARTY to a message
no-ev conv=carol@localhost
no-ev text=retracted a message
disconnect
SCRIPT
pass "a stranger's reaction or retraction opens no conversation, a contact's still shows"

# 11. A forged retraction of a message we never saw must not use up the
# notice of the genuine author's later retraction of the same id: both are
# shown, each with its sender.
ROOM2="m14room2@conference.localhost"
peer_bg "$WORK/carol11.log" carol --stay 40 --do "join $ROOM2 carolnick" \
	--do "sleep 14" \
	--do "raw <message to='$ROOM2' type='groupchat' id='fk1'><retract xmlns='$NS_T' id='unseen-1'/>$FB</message>"
peer_bg "$WORK/bob11.log" bob --stay 40 --do "join $ROOM2 bobnick" \
	--do "sleep 18" \
	--do "raw <message to='$ROOM2' type='groupchat' id='fk2'><retract xmlns='$NS_T' id='unseen-1'/>$FB</message>"
run_harness alice <<SCRIPT
connect 30
join $ROOM2 alicenick
expect-ev timeout=30 kind=system ctype=chat text=carolnick retracted a message
expect-ev timeout=30 kind=system ctype=chat text=bobnick retracted a message
leave $ROOM2
disconnect
SCRIPT
pass "a forged retraction of an unseen id does not hide the genuine one"
