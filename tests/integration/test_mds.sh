#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
# M14.8: XEP-0490 Message Displayed Synchronization, outgoing half. Run with:
#   PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_mds.sh
# The harness (alice) focuses conversations; a second alice resource reads the
# published PEP items back. MDS is an xmpp2 feature; with prpl-jabber the
# script is skipped.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"

if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: MDS is an xmpp2 feature (PRPL=$PRPL)"
	exit 77
fi
test_init mds

NODE=urn:xmpp:mds:displayed:0
ROOM=mdsroom@conference.localhost

# published_ids FILE CONV: stanza-ids published for CONV, oldest first
published_ids() {
	sed -n "s/.*published displayed conv=$2 by=[^ ]* id=\\([^ ]*\\).*/\\1/p" "$1"
}

# 1. 1:1: bob writes two messages; focusing publishes the newest stanza-id
# once, a repeated focus nothing, a focus within the throttle window nothing,
# a later focus the newer one.
run_peer bob --do "send alice@localhost m1" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
wait m1 20
focus bob@localhost
expect-debug cat=xmpp2-mds text=published displayed conv=bob@localhost
focus bob@localhost
sleep 1
count-debug cat=xmpp2-mds n=1 text=published displayed conv=bob@localhost
disconnect
SCRIPT
ID1="$(published_ids "$H_ERR" bob@localhost | tail -1)"
[[ -n "$ID1" ]] || fail "no stanza-id published for bob"
out="$(PEER_RESOURCE=phone run_peer alice --do "pep-get $NODE bob@localhost")"
grep -qx "PEER-PEP item=bob@localhost by=alice@localhost id=$ID1" <<<"$out" ||
	{ echo "$out"; fail "item of bob is not by the account archive with id $ID1"; }
pass "focus publishes the newest stanza-id of a 1:1 chat to $NODE"

peer_bg "$WORK/bob2.log" bob --stay 1 --do "wait go 30" \
	--do "send alice@localhost m2"
BOB_PID=$PEER_PID
run_harness alice --debug <<SCRIPT
connect 30
send bob@localhost go
wait m2 20
focus bob@localhost
expect-debug cat=xmpp2-mds text=published displayed conv=bob@localhost
disconnect
SCRIPT
wait "$BOB_PID" || { cat "$WORK/bob2.log"; fail "bob peer failed"; }
ID2="$(published_ids "$H_ERR" bob@localhost | tail -1)"
[[ -n "$ID2" && "$ID2" != "$ID1" ]] || fail "newer message, same id ($ID2)"
out="$(PEER_RESOURCE=phone run_peer alice --do "pep-get $NODE")"
grep -qx "PEER-PEP item=bob@localhost by=alice@localhost id=$ID2" <<<"$out" ||
	{ echo "$out"; fail "item of bob was not replaced by id $ID2"; }
[[ "$(grep -c "item=bob@localhost" <<<"$out")" == 1 ]] ||
	{ echo "$out"; fail "more than one item for bob"; }
pass "a newer message publishes a newer stanza-id (one item per chat)"

# 2. Throttle: a second message and focus within the window is held back.
peer_bg "$WORK/bob3.log" bob --stay 1 --do "wait go 30" \
	--do "send alice@localhost t1" --do "sleep 1" \
	--do "send alice@localhost t2"
BOB_PID=$PEER_PID
run_harness alice --debug <<SCRIPT
connect 30
send bob@localhost go
wait t1 20
focus bob@localhost
expect-debug cat=xmpp2-mds text=published displayed conv=bob@localhost
wait t2 20
focus bob@localhost
expect-debug cat=xmpp2-mds text=throttled for bob@localhost
count-debug cat=xmpp2-mds n=1 text=published displayed conv=bob@localhost
disconnect
SCRIPT
wait "$BOB_PID" || { cat "$WORK/bob3.log"; fail "bob peer failed"; }
pass "a second focus within the throttle window publishes nothing"

# 3. Rooms: focusing a room publishes the room's own stanza-id under the
# room JID.
run_peer carol --do "join $ROOM carol" --do "groupsend $ROOM r1" \
	--do "sleep 1" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
join $ROOM alice
expect-ev kind=recv conv=$ROOM texteq=r1
focus $ROOM
expect-debug cat=xmpp2-mds text=published displayed conv=$ROOM by=$ROOM
disconnect
SCRIPT
ID3="$(published_ids "$H_ERR" "$ROOM" | tail -1)"
[[ -n "$ID3" ]] || fail "no stanza-id published for the room"
out="$(PEER_RESOURCE=phone run_peer alice --do "pep-get $NODE $ROOM")"
grep -qx "PEER-PEP item=$ROOM by=$ROOM id=$ID3" <<<"$out" ||
	{ echo "$out"; fail "room item is not by the room with id $ID3"; }
pass "focus publishes a room's stanza-id under the room JID"

# 4. Account option off: nothing is published.
run_peer bob --do "send alice@localhost off1" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
pref b:mds_sync=0
wait off1 20
focus bob@localhost
sleep 2
no-debug timeout=1 cat=xmpp2-mds text=published displayed conv=bob@localhost
disconnect
SCRIPT
pass "no publication with the account option off"

# 5. Focusing the conversation of a private message to a room occupant
# (room/nick) publishes nothing: its bare JID is the room, whose last message
# would be marked as displayed.
peer_bg "$WORK/carol5.log" carol --stay 40 --do "join $ROOM carol5" \
	--do "sleep 9" --do "groupsend $ROOM r5" \
	--do "send $ROOM/alice5 pm-in-room"
run_harness alice --debug <<SCRIPT
connect 30
join $ROOM alice5
expect-ev timeout=25 kind=recv ctype=chat text=r5
expect-ev timeout=25 kind=recv text=pm-in-room
focus $ROOM/carol5
sleep 2
no-debug timeout=1 cat=xmpp2-mds text=published displayed conv=$ROOM
disconnect
SCRIPT
pass "focusing a room private message conversation publishes nothing"
