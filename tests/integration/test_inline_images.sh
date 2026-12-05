#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
# Inline images from shared links (PLAN M14.10, ARCHITECTURE 7.19). Peers
# upload pictures to Prosody's http_file_share (https URLs, XMPP2_UPLOAD_HTTPS)
# and send the links; the harness (alice) must show the text at once and the
# picture as a follow-up IMAGES line. Needs prpl-xmpp2:
#   PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_inline_images.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"

if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: inline images are an xmpp2 feature (PRPL=$PRPL)"
	exit 77
fi
# The test server is on localhost, which the plugin refuses to fetch from
# (7.19); the build with test hooks allows it on request.
test_hooks_enabled || { echo "SKIP: local fetch needs -DXMPP2_TEST_HOOKS=ON"; exit 77; }
export XMPP2_TEST_ALLOW_LOCAL_IMG=1
export XMPP2_UPLOAD_HTTPS=1
test_init inline-images

MUC=images-room@conference.localhost

# A real 8x8 PNG, a text file named like an image, and a 100 KB PNG (valid
# header, junk after the image data, which decoders ignore).
python3 - "$WORK" <<'PY'
import struct, sys, zlib
w = sys.argv[1]
def chunk(t, d):
    c = struct.pack(">I", len(d)) + t + d
    return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
rows = b"".join(b"\x00" + b"\xff\x00\x00" * 8 for _ in range(8))
png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 8, 8, 8, 2, 0, 0, 0))
       + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
open(w + "/good.png", "wb").write(png)
open(w + "/big.png", "wb").write(png + b"\0" * 100000)
open(w + "/fake.png", "wb").write(b"<html>this is not a picture</html>\n")
PY

upload() { # FILE -> URL on stdout
	run_peer bob --do "upload $WORK/$1" | sed -n 's/^PEER-URL //p'
}
GOOD="$(upload good.png)"
BIG="$(upload big.png)"
FAKE="$(upload fake.png)"
[[ "$GOOD" == https://localhost:"$XMPP_HTTPS_PORT"/* ]] || fail "not an https URL: $GOOD"

oob() { # TO URL: a message as other clients send an upload
	echo "raw <message to='$1' type='chat'><body>$2</body><x xmlns='jabber:x:oob'><url>$2</url></x></message>"
}

HUSERDIR="$WORK/alice-userdir"
export HUSERDIR

# 1. Contact (bob is in the roster): body plus x:oob, then a bare link. The
# text comes first, the picture follows as a separate IMAGES line.
peer_bg "$WORK/bob.log" bob --stay 40 --do "sleep 6" \
	--do "$(oob alice@localhost "$GOOD")" --do "send alice@localhost $GOOD"
BOB_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
buddy-add bob@localhost
expect-next timeout=20 kind=recv conv=bob@localhost noflag=IMAGES text=/good.png
expect-next timeout=20 kind=recv conv=bob@localhost flag=IMAGES
expect-debug cat=xmpp2-inlineimg text=showed a 8x8 picture
sleep 2
count-ev kind=recv conv=bob@localhost flag=IMAGES n=2
disconnect
SCRIPT
kill "$BOB_PID" 2>/dev/null || true
pass "roster contact: link text first, picture as a follow-up IMAGES line (x:oob and bare link)"

# 2. Not shown: a stranger (not in the roster), a file that is not an image
# although named like one, and a link inside a sentence. With the contacts
# option off nothing is fetched at all. Then our own link (outbound, 1:1).
peer_bg "$WORK/carol.log" carol --stay 40 --do "sleep 6" \
	--do "send alice@localhost $GOOD"
CAROL_PID=$PEER_PID
peer_bg "$WORK/bob2.log" bob --stay 40 --do "sleep 6" \
	--do "send alice@localhost $FAKE" \
	--do "send alice@localhost look at $GOOD please"
BOB_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=20 kind=recv conv=carol@localhost text=/good.png
expect-ev timeout=20 kind=recv conv=bob@localhost text=/fake.png
expect-ev timeout=20 kind=recv conv=bob@localhost text=please
expect-debug timeout=10 cat=xmpp2-inlineimg text=not a usable image
sleep 2
no-ev timeout=1 kind=recv flag=IMAGES
count-debug cat=xmpp2-inlineimg n=1 text=not a usable image
send bob@localhost $GOOD
expect-ev timeout=20 kind=sent conv=bob@localhost flag=SEND|IMAGES
pref b:inline_images=0
send bob@localhost $GOOD
sleep 3
count-ev kind=sent flag=IMAGES n=1
pref b:inline_images=1
disconnect
SCRIPT
kill "$BOB_PID" "$CAROL_PID" 2>/dev/null || true
pass "stranger, non-image bytes, link in a sentence and the option off show no picture; our own link does"

# 3. The size cap: 100 KB picture with a 16 KiB cap is refused from the head
# (Content-Length), the small one still shows.
peer_bg "$WORK/bob3.log" bob --stay 40 --do "sleep 6" \
	--do "send alice@localhost $BIG" --do "send alice@localhost $GOOD"
BOB_PID=$PEER_PID
run_harness alice --pref i:inline_images_max_kib=16 <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=20 kind=recv conv=bob@localhost flag=IMAGES
expect-debug cat=xmpp2-inlineimg text=body too large
sleep 1
count-ev kind=recv flag=IMAGES n=1
disconnect
SCRIPT
kill "$BOB_PID" 2>/dev/null || true
pass "size cap: the picture over the cap is not downloaded, the one under it is shown"

# 4. Our own message from another device (carbon) and a catch-up from the
# archive (bob wrote while alice was offline): both get their picture. A
# burst of twelve in the archive shows the newest ten (2 fetching, 8 queued).
PEER_RESOURCE=phone peer_bg "$WORK/phone.log" alice --stay 40 \
	--do "carbons on" --do "sleep 6" --do "send bob@localhost $GOOD"
PHONE_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=20 kind=sent conv=bob@localhost flag=SEND|REMOTE_SEND|IMAGES
expect-ev timeout=5 kind=sent conv=bob@localhost flag=REMOTE_SEND noflag=IMAGES text=/good.png
disconnect
SCRIPT
kill "$PHONE_PID" 2>/dev/null || true
pass "own message from another device (carbon) gets its picture as SEND|REMOTE_SEND"

BURST=()
for i in $(seq 1 12); do BURST+=(--do "send alice@localhost $GOOD"); done
run_peer bob "${BURST[@]}" >/dev/null
run_harness alice <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=20 kind=recv conv=bob@localhost flag=DELAYED|IMAGES
sleep 4
count-ev kind=recv conv=bob@localhost noflag=IMAGES n=12 text=/good.png
count-ev kind=recv conv=bob@localhost flag=DELAYED|IMAGES n=10
count-debug cat=xmpp2-inlineimg n=2 text=queue full
disconnect
SCRIPT
pass "archive catch-up: 12 links, newest 10 pictures (2 active, 8 queued), delayed flag kept"

# 5. Rooms: off by default, on with the second option. Our own reflected
# message counts as ours (contacts option) and is shown in both cases.
peer_bg "$WORK/room.log" carol --stay 40 --do "join $MUC carolnick" \
	--do "sleep 6" --do "groupsend $MUC $GOOD"
CAROL_PID=$PEER_PID
run_harness alice <<SCRIPT
connect 30
join $MUC alicenick
expect-ev timeout=20 kind=recv ctype=chat who=carolnick text=/good.png
sleep 2
no-ev timeout=1 ctype=chat flag=IMAGES who=carolnick
groupsend $MUC $GOOD
expect-ev timeout=20 kind=sent ctype=chat flag=SEND|IMAGES
disconnect
SCRIPT
kill "$CAROL_PID" 2>/dev/null || true
peer_bg "$WORK/room2.log" carol --stay 40 --do "join $MUC carolnick" \
	--do "sleep 6" --do "groupsend $MUC $GOOD"
CAROL_PID=$PEER_PID
run_harness alice --pref b:inline_images_rooms=1 <<SCRIPT
connect 30
join $MUC alicenick
expect-ev timeout=20 kind=recv ctype=chat who=carolnick flag=IMAGES
disconnect
SCRIPT
kill "$CAROL_PID" 2>/dev/null || true
pass "rooms: no picture by default, picture with the rooms option; own reflection shown"

# 5b. A delayed room message under our nick is not ours: the previous holder
# of the nick left a link in the room, we join with the nick and the room
# history shows it. With the rooms option off (the default) nothing is
# fetched; before the fix the nick alone made it "ours" and it was.
run_peer bob --do "join images-hist@conference.localhost alicenick" \
	--do "groupsend images-hist@conference.localhost $GOOD" \
	--do "sleep 1" --do "leave images-hist@conference.localhost" >/dev/null
run_harness alice --pref b:inline_images_rooms=0 <<SCRIPT
connect 30
join images-hist@conference.localhost alicenick
expect-ev timeout=20 ctype=chat text=/good.png
sleep 3
no-ev timeout=1 ctype=chat flag=IMAGES
disconnect
SCRIPT
pass "rooms: a delayed message under our nick from a previous holder is not ours"

# 6. Sign-off while fetches run: no crash, no critical, no lingering fetch.
run_peer bob "${BURST[@]}" >/dev/null
run_harness alice --debug <<SCRIPT
connect 30
buddy-add bob@localhost
expect-ev timeout=20 kind=recv conv=bob@localhost text=/good.png
disconnect
SCRIPT
# (the harness has startup criticals of its own; ours start with "xmpp2:")
if grep "CRITICAL" "$H_ERR" | grep -q "xmpp2:"; then
	grep "CRITICAL" "$H_ERR" >&2
	fail "critical while closing with fetches in flight"
fi
pass "sign-off with pictures being fetched is clean"
