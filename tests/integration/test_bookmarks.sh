#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# M14.2 room bookmark sync, XEP-0402 over PEP (Prosody mod_bookmarks, so the
# server advertises urn:xmpp:bookmarks:1#compat). The peer is the same
# account on another device (alice/phone):
# 1. Bookmarks published by the phone become saved chats (name, nick,
#    password, auto-join, group), auto-join rooms are joined once, and a
#    chat that only exists locally is published.
# 2. Live: a bookmark added, changed and retracted on the phone shows up,
#    updates and disappears here without a reconnect, auto-joining the new one.
# 3. Two-way: renaming and removing a saved chat here publishes and retracts.
# 4. A chat created by the sync disappears at the next login when its
#    bookmark was retracted meanwhile; a local chat that was never a bookmark
#    stays; with the option off nothing is fetched or published.
# 5. A bookmark whose id is not a plain room JID is ignored.
# 6. A room password typed here is not published.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
[[ "$PRPL" == "prpl-xmpp2" ]] || { echo "SKIP: needs PRPL=prpl-xmpp2"; exit 77; }
test_init bookmarks

HUSERDIR="$WORK/alice-userdir"
export HUSERDIR
export PEER_RESOURCE=phone
TAG="$$-$RANDOM"
MUC=conference.localhost
RA="bma-$TAG@$MUC"
RB="bmb-$TAG@$MUC"
RC="bmc-$TAG@$MUC"
RL="bml-$TAG@$MUC"
BM="xmlns='urn:xmpp:bookmarks:1'"
PUBOPT="<publish-options><x xmlns='jabber:x:data' type='submit'><field var='FORM_TYPE' type='hidden'><value>http://jabber.org/protocol/pubsub#publish-options</value></field><field var='pubsub#persist_items'><value>true</value></field><field var='pubsub#max_items'><value>max</value></field><field var='pubsub#send_last_published_item'><value>never</value></field><field var='pubsub#access_model'><value>whitelist</value></field></x></publish-options>"

# pub ID ROOM CONFERENCE_ATTRS CHILDREN: raw publish IQ of one bookmark
pub() {
	echo "raw <iq type='set' id='$1'><pubsub xmlns='http://jabber.org/protocol/pubsub'><publish node='urn:xmpp:bookmarks:1'><item id='$2'><conference $BM $3>$4</conference></item></publish>$PUBOPT</pubsub></iq>"
}
ok() { echo "expect-stanza <iq(?=[^>]*type=.result.)(?=[^>]*id=.$1.)"; }
# query ID: ask the server for the whole node
query() {
	echo "raw <iq type='get' id='$1'><pubsub xmlns='http://jabber.org/protocol/pubsub'><items node='urn:xmpp:bookmarks:1'/></pubsub></iq>"
}
# server_has ID ROOM...: the node holds exactly the ROOMs (as items)
server_state() {
	local id="$1"
	shift
	local args=(--do "clear" --do "$(query "$id")"
		--do "expect-stanza <iq(?=[^>]*id=.$id.)(?=[^>]*type=.result.)")
	local r
	for r in "$@"; do
		case "$r" in
		-*) args+=(--do "no-stanza <iq(?=[^>]*id=.$id.).*item id=.${r#-}.") ;;
		*) args+=(--do "expect-stanza <iq(?=[^>]*id=.$id.).*item id=.$r.") ;;
		esac
	done
	run_peer alice "${args[@]}" >/dev/null
}

# 1. Seed from the phone, local-only chat, first login.
run_peer alice \
	--do "$(pub seedA "$RA" "name='RoomA' autojoin='true'" "<nick>Ann</nick><password>pw-a</password>")" \
	--do "$(ok seedA)" \
	--do "$(pub seedB "$RB" "name='RoomB'" "")" \
	--do "$(ok seedB)" \
	--do "$(pub seedBad "not-a-room-jid" "name='Bad'" "")" >/dev/null
run_harness alice <<SCRIPT
chat-add $RL Zed alias=LocalL
connect 30
expect-chat $RA alias=RoomA nick=Ann password=pw-a autojoin=1 synced=1 group=Bookmarks timeout=20
expect-chat $RB alias=RoomB autojoin=0 synced=1 group=Bookmarks
expect-chat $RL alias=LocalL nick=Zed synced=1 timeout=10
expect-debug cat=xmpp2-bookmarks text=auto-joining $RA
expect-debug cat=xmpp2-mam timeout=15 text=room $RA:
no-debug cat=xmpp2-bookmarks text=auto-joining $RB
no-debug cat=xmpp2-mam text=room $RB:
count-debug cat=xmpp2-bookmarks n=1 text=publishing $RL
sleep 2
disconnect
SCRIPT
server_state q1 "$RA" "$RB" "$RL"
pass "phone bookmarks became saved chats, auto-join joined, local chat published"

# 2. Live changes from the phone.
peer_bg "$WORK/phone2.log" alice --stay 3 \
	--do "sleep 7" \
	--do "$(pub liveC "$RC" "name='RoomC' autojoin='true'" "<nick>Cy</nick>")" \
	--do "sleep 4" \
	--do "$(pub liveA "$RA" "name='RenamedA' autojoin='true'" "<nick>Ann</nick><password>pw-a</password>")" \
	--do "sleep 3" \
	--do "raw <iq type='set' id='liveB'><pubsub xmlns='http://jabber.org/protocol/pubsub'><retract node='urn:xmpp:bookmarks:1' notify='true'><item id='$RB'/></retract></pubsub></iq>"
PHONE_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
expect-chat $RA alias=RoomA timeout=20
sleep 3
expect-chat $RC alias=RoomC nick=Cy autojoin=1 synced=1 timeout=20
expect-debug cat=xmpp2-bookmarks text=auto-joining $RC
expect-chat $RA alias=RenamedA timeout=20
expect-chat $RB exists=0 timeout=20
no-debug cat=xmpp2-bookmarks text=publishing
disconnect
SCRIPT
wait "$PHONE_PID" 2>/dev/null || true
pass "live add, update and retract from the phone, no echo published back"

# 3. Two-way: rename, change auto-join, remove here.
run_harness alice <<SCRIPT
connect 30
expect-debug cat=xmpp2-bookmarks timeout=20 text=synced
expect-chat $RL synced=1
chat-set $RL alias=LocalRenamed autojoin=1
sleep 3
chat-remove $RA
sleep 3
disconnect
SCRIPT
server_state q2 "$RL" "$RC" "-$RA" "-$RB"
run_peer alice --do "clear" --do "$(query q3)" \
	--do "expect-stanza <iq(?=[^>]*id=.q3.).*item id=.$RL.[^>]*>\\s*<conference(?=[^>]*name=.LocalRenamed.)(?=[^>]*autojoin=.true.)" >/dev/null
pass "rename and auto-join change published, removal retracted"

# 4. A bookmark retracted while we were away removes the synced chat. A local
# chat that is not on the server is never deleted: with the option off it is
# left alone, with it on it is published (and from then on a bookmark).
run_peer alice \
	--do "raw <iq type='set' id='gone'><pubsub xmlns='http://jabber.org/protocol/pubsub'><retract node='urn:xmpp:bookmarks:1' notify='true'><item id='$RC'/></retract></pubsub></iq>" \
	--do "$(ok gone)" >/dev/null
run_harness alice --pref b:bookmarks_sync=0 <<SCRIPT
chat-add bmu-$TAG@$MUC alias=OnlyLocal
connect 30
sleep 3
no-debug cat=xmpp2-bookmarks text=synced
no-debug cat=xmpp2-bookmarks text=publishing
expect-chat bmu-$TAG@$MUC alias=OnlyLocal synced=0
expect-chat $RC alias=RoomC
disconnect
SCRIPT
run_harness alice --pref b:bookmarks_sync=1 <<SCRIPT
connect 30
expect-chat $RC exists=0 timeout=20
expect-chat bmu-$TAG@$MUC alias=OnlyLocal synced=1 timeout=10
expect-chat $RL alias=LocalRenamed
disconnect
SCRIPT
server_state q4 "bmu-$TAG@$MUC" "$RL" "-$RC"
pass "a retracted bookmark removes its synced chat; local chats are never deleted"

# 5. The malformed bookmark of step 1 never became a chat.
run_harness alice --pref b:bookmarks_sync=1 <<SCRIPT
connect 30
sleep 3
expect-chat not-a-room-jid@$MUC exists=0
disconnect
SCRIPT
pass "bookmark with a bad id ignored"

# 6. A room password typed here is never published (a bookmark is stored in
# the clear): the chat is published without it and keeps it locally.
RP="bmp-$TAG@$MUC"
run_harness alice <<SCRIPT
chat-add $RP Pat alias=WithPassword password=local-pw
connect 30
expect-debug cat=xmpp2-bookmarks timeout=20 text=publishing $RP
expect-chat $RP alias=WithPassword nick=Pat password=local-pw
sleep 2
disconnect
SCRIPT
server_state q6 "$RP"
run_peer alice --do "clear" --do "$(query q6b)" \
	--do "expect-stanza <iq(?=[^>]*id=.q6b.).*item id=.$RP." \
	--do "no-stanza local-pw" >/dev/null
pass "a local room password is not published, and stays local"
