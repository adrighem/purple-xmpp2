#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# M14.1 MUC Self-Ping (XEP-0410):
# 1. A quiet room is pinged once the idle interval has passed; Prosody
#    answers on behalf of the occupant: "still joined", no rejoin.
# 2. A room with traffic is not pinged.
# 3. The server silently forgets our occupant (prosodyctl shell): the ping
#    gets not-acceptable, the room is rejoined with one system notice, and
#    a message sent while we were gone arrives through the MAM catch-up.
# 4. A room that was left is not pinged.
# Needs PRPL=prpl-xmpp2 and -DXMPP2_TEST_HOOKS=ON (idle interval hook).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: test_selfping needs PRPL=prpl-xmpp2"
	exit 77
fi
test_hooks_enabled || { echo "SKIP: idle interval needs -DXMPP2_TEST_HOOKS=ON"; exit 77; }
test_init selfping

TAG="$$-$RANDOM"
CONTAINER="${XMPP2_TEST_CONTAINER:-xmpp2-test-prosody}"

# 1. Quiet room: ping, answered, still joined.
export XMPP2_TEST_SELFPING_SECS=4
ROOM1="m14s1-$TAG@conference.localhost"
run_harness alice <<SCRIPT
connect 30
join $ROOM1 alice
expect-debug cat=xmpp2-selfping timeout=20 text=idle, pinging $ROOM1/alice
expect-debug cat=xmpp2-selfping timeout=10 text=still joined
no-debug cat=xmpp2-selfping text=rejoining
disconnect
SCRIPT
pass "idle room pinged, answered, no rejoin"

# 2. Traffic keeps the room quiet for the pinger: bob posts every second.
export XMPP2_TEST_SELFPING_SECS=6
ROOM2="m14s2-$TAG@conference.localhost"
peer_bg "$WORK/bob2.log" bob --stay 2 --do "join $ROOM2 bob" \
	--do "groupsendmany $ROOM2 14 tick 1000"
run_harness alice <<SCRIPT
connect 30
join $ROOM2 alice
expect-ev kind=recv conv=$ROOM2 timeout=10 text=tick-
sleep 9
no-debug cat=xmpp2-selfping text=idle, pinging
disconnect
SCRIPT
wait "$PEER_PID" 2>/dev/null || true
pass "a room with traffic is not pinged"

# 3. The server forgets our occupant: rejoin, one notice, MAM catch-up.
export XMPP2_TEST_SELFPING_SECS=14
ROOM3="m14s3-$TAG@conference.localhost"
peer_bg "$WORK/bob3.log" bob --stay 2 --do "join $ROOM3 bob" \
	--do "sleep 8" --do "groupsend $ROOM3 lostmsg-$TAG"
BOB_PID=$PEER_PID
(
	wait_for_line "$WORK/h-$((HN + 1)).out" "OK join: $ROOM3" 60 &&
	sleep 2 &&
	podman exec "$CONTAINER" prosodyctl shell \
		"> local r = prosody.hosts['conference.localhost'].modules.muc.get_room_from_jid('$ROOM3'); for nick, occ in r:each_occupant() do if nick:match('/alice\$') then for rj in occ:each_session() do r._jid_nick[rj] = nil end; r._occupants[nick] = nil end end" \
		>"$WORK/drop.log" 2>&1
) &
DROP_PID=$!
run_harness alice <<SCRIPT
connect 30
join $ROOM3 alice
expect-debug cat=xmpp2-selfping timeout=40 text=not joined any more
expect-ev kind=system conv=$ROOM3 timeout=15 text=Rejoined room after a lost connection
expect-ev kind=recv conv=$ROOM3 timeout=20 text=lostmsg-$TAG
expect-debug cat=xmpp2-selfping timeout=25 text=still joined
count-ev kind=system n=1 text=Rejoined room
count-ev kind=recv n=1 text=lostmsg-$TAG
disconnect
SCRIPT
wait "$DROP_PID" || { cat "$WORK/drop.log"; fail "could not drop the occupant"; }
wait "$BOB_PID" 2>/dev/null || true
pass "dropped occupant detected, rejoined with one notice, gap caught up"

# 4. A room that was left is not pinged.
export XMPP2_TEST_SELFPING_SECS=4
ROOM4="m14s4-$TAG@conference.localhost"
run_harness alice <<SCRIPT
connect 30
join $ROOM4 alice
sleep 1
leave $ROOM4
sleep 1
clear-debug
no-debug cat=xmpp2-selfping timeout=9 text=idle, pinging
disconnect
SCRIPT
pass "a room that was left is not pinged"
