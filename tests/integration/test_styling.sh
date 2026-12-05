#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
# XEP-0393 message styling, receiving (PLAN M14.11, ARCHITECTURE 7.20). A
# slixmpp peer (bob) sends styled bodies; the harness (alice) must get the
# libpurple HTML (checked with the harness' html=/htmleq= filters; EV lines
# and text= have markup stripped). Needs prpl-xmpp2:
#   PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_styling.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib.sh
source "$HERE/lib.sh"

if [[ "$PRPL" != "prpl-xmpp2" ]]; then
	echo "SKIP: message styling is an xmpp2 feature (PRPL=$PRPL)"
	exit 77
fi
test_init styling

# one userdir: the archive position survives, so a later run is not handed
# the messages of an earlier one again
HUSERDIR="$WORK/alice-userdir"
export HUSERDIR

msg() { # ID BODY [EXTRA CHILDREN]: a chat message from bob to alice
	echo "raw <message to='alice@localhost' type='chat' id='$1'><body>$2</body>${3:-}</message>"
}

# 1. Spans, blocks, quotes, escaping: rendered, directives kept visible.
peer_bg "$WORK/bob.log" bob --stay 40 --do "sleep 6" \
	--do "$(msg s1 'This is *bold* and _it_ and ~gone~ and `code`.')" \
	--do "$(msg s2 'a &lt; b &amp; c')" \
	--do "$(msg s3 '*&lt;script&gt;alert(1)&lt;/script&gt;* &amp;amp;')" \
	--do "$(msg s4 '&gt; quoted *x*&#10;plain')" \
	--do "$(msg s5 '```&#10;*not bold*&#10;```')" \
	--do "$(msg s6 'see https://example.org/a_b_c and _it_')" \
	--do "$(msg s7 '2 * 3 * 4 and snake_case_name')" \
	--do "$(msg s8 '*nested _both_* ok')"
BOB_PID=$PEER_PID
run_harness alice <<'SCRIPT'
connect 30
expect-ev timeout=20 kind=recv conv=bob@localhost htmleq=This is <b>*bold*</b> and <i>_it_</i> and <s>~gone~</s> and <font face="monospace">`code`</font>.
expect-ev timeout=10 kind=recv htmleq=a &lt; b &amp; c
expect-ev timeout=10 kind=recv htmleq=<b>*&lt;script&gt;alert(1)&lt;/script&gt;*</b> &amp;amp;
expect-ev timeout=10 kind=recv htmleq=<font color="#808080">&gt; quoted <b>*x*</b></font><br>plain
expect-ev timeout=10 kind=recv htmleq=<font face="monospace">```</font><br><font face="monospace">*not bold*</font><br><font face="monospace">```</font>
expect-ev timeout=10 kind=recv htmleq=see https://example.org/a_b_c and <i>_it_</i>
expect-ev timeout=10 kind=recv htmleq=2 * 3 * 4 and snake_case_name
expect-ev timeout=10 kind=recv htmleq=<b>*nested <i>_both_</i>*</b> ok
expect-ev timeout=10 kind=recv texteq=*nested _both_* ok
no-ev timeout=1 html=<script
disconnect
SCRIPT
kill "$BOB_PID" 2>/dev/null || true
pass "spans, quote, pre block, links, plain text and escaping render as specified"

# 2. Not styled: <unstyled/>, XHTML-IM (its own formatting wins), a
# correction (the marker is part of the text, the styling applies after it).
XHTML="<html xmlns='http://jabber.org/protocol/xhtml-im'><body xmlns='http://www.w3.org/1999/xhtml'><p>*zz* <b>real</b></p></body></html>"
peer_bg "$WORK/bob2.log" bob --stay 40 --do "sleep 6" \
	--do "$(msg u1 '*not bold*' "<unstyled xmlns='urn:xmpp:styling:0'/>")" \
	--do "$(msg u2 '*zz* real' "$XHTML")" \
	--do "$(msg c1 'hello')" \
	--do "raw <message to='alice@localhost' type='chat' id='c2'><body>*fixed* now</body><replace xmlns='urn:xmpp:message-correct:0' id='c1'/></message>"
BOB_PID=$PEER_PID
run_harness alice <<'SCRIPT'
connect 30
expect-ev timeout=20 kind=recv htmleq=*not bold*
expect-ev timeout=10 kind=recv html=<b>real</b>
expect-ev timeout=10 kind=recv text=corrected:
sleep 1
no-ev timeout=1 html=<b>*not bold*
no-ev timeout=1 html=<b>*zz*
expect-ev timeout=2 kind=recv html=corrected: <b>*fixed*</b> now
disconnect
SCRIPT
kill "$BOB_PID" 2>/dev/null || true
pass "<unstyled/> and XHTML-IM are left alone; a correction is styled after its marker"

# 3. The account option turns rendering off and stops advertising the
# feature; with it on the feature is in the disco#info of the client.
peer_bg "$WORK/bob3.log" bob --stay 40 --do "sleep 6" \
	--do "$(msg o1 '*bold*')" --do "disco alice@localhost/harness"
BOB_PID=$PEER_PID
run_harness alice --pref b:message_styling=1 <<'SCRIPT'
connect 30
expect-ev timeout=20 kind=recv htmleq=<b>*bold*</b>
sleep 3
disconnect
SCRIPT
wait_for_line "$WORK/bob3.log" "PEER-FEATURE urn:xmpp:styling:0" 10 ||
	{ cat "$WORK/bob3.log"; fail "styling is not advertised with the option on"; }
kill "$BOB_PID" 2>/dev/null || true

peer_bg "$WORK/bob4.log" bob --stay 40 --do "sleep 6" \
	--do "$(msg o2 '*bold*')" --do "disco alice@localhost/harness"
BOB_PID=$PEER_PID
run_harness alice --pref b:message_styling=0 <<'SCRIPT'
connect 30
expect-ev timeout=20 kind=recv htmleq=*bold*
sleep 3
disconnect
SCRIPT
wait_for_line "$WORK/bob4.log" "PEER-FEATURE" 10 ||
	{ cat "$WORK/bob4.log"; fail "no disco answer from the harness"; }
if grep -q "PEER-FEATURE urn:xmpp:styling:0" "$WORK/bob4.log"; then
	fail "styling is advertised with the option off"
fi
kill "$BOB_PID" 2>/dev/null || true
pass "account option off: plain text and no urn:xmpp:styling:0 feature; on: both"
