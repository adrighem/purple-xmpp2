#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# M14.2 room bookmark sync, XEP-0048 fallback: server profile pep,bookmarks
# (no PEP service, no bookmark conversion; private XML storage only).
# 1. Bookmarks in the private storage become saved chats, auto-join rooms are
#    joined, a local-only chat is added to the storage, and what the plugin
#    does not own (a <url/>) stays.
# 2. Renaming, changing auto-join and removing a saved chat here are written
#    back (the whole storage is replaced, keeping the <url/>).
# Run: PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_bookmarks_legacy.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"
[[ "$PRPL" == "prpl-xmpp2" ]] || { echo "SKIP: needs PRPL=prpl-xmpp2"; exit 77; }
export XMPP2_SERVER_PROFILE=pep,bookmarks
test_init bookmarks_legacy

HUSERDIR="$WORK/alice-userdir"
export HUSERDIR
export PEER_RESOURCE=phone
TAG="$$-$RANDOM"
MUC=conference.localhost
RA="bga-$TAG@$MUC"
RL="bgl-$TAG@$MUC"
GET="<iq type='get' id='GID'><query xmlns='jabber:iq:private'><storage xmlns='storage:bookmarks'/></query></iq>"

# storage_has ID PATTERN...: the stored bookmarks match each regex
storage_state() {
	local id="$1"
	shift
	local args=(--do "clear" --do "raw ${GET//GID/$id}"
		--do "expect-stanza <iq(?=[^>]*id=.$id.)(?=[^>]*type=.result.)")
	local p
	for p in "$@"; do
		case "$p" in
		-*) args+=(--do "no-stanza <iq(?=[^>]*id=.$id.).*${p#-}") ;;
		*) args+=(--do "expect-stanza <iq(?=[^>]*id=.$id.).*$p") ;;
		esac
	done
	run_peer alice "${args[@]}" >/dev/null
}

run_peer alice \
	--do "raw <iq type='set' id='seed'><query xmlns='jabber:iq:private'><storage xmlns='storage:bookmarks'><url name='keep' url='http://example.org/keep'/><conference name='RoomA' autojoin='true' jid='$RA'><nick>Ann</nick><password>pw-a</password></conference></storage></query></iq>" \
	--do "expect-stanza <iq(?=[^>]*id=.seed.)(?=[^>]*type=.result.)" >/dev/null
run_harness alice <<SCRIPT
chat-add $RL Zed alias=LocalL
connect 30
expect-chat $RA alias=RoomA nick=Ann password=pw-a autojoin=1 synced=1 group=Bookmarks timeout=20
expect-debug cat=xmpp2-bookmarks text=synced 1 bookmarks (XEP-0048)
expect-debug cat=xmpp2-bookmarks text=auto-joining $RA
expect-debug cat=xmpp2-mam timeout=15 text=room $RA:
expect-chat $RL alias=LocalL synced=1 timeout=10
disconnect
SCRIPT
storage_state g1 "url[^>]*keep" "jid=.$RA." "jid=.$RL."
pass "private storage bookmarks became saved chats; local chat and url kept"

run_harness alice <<SCRIPT
connect 30
expect-debug cat=xmpp2-bookmarks timeout=20 text=synced
chat-set $RL alias=LocalRenamed autojoin=1
sleep 3
chat-remove $RA
sleep 3
disconnect
SCRIPT
storage_state g2 "url[^>]*keep" "-jid=.$RA." \
	"<conference(?=[^>]*jid=.$RL.)(?=[^>]*name=.LocalRenamed.)(?=[^>]*autojoin=.true.)"
pass "rename, auto-join and removal written back to the private storage"
