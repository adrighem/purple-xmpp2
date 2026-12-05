# purple-xmpp2 v1 plan

Milestones in dependency order. Each lists the files it owns, so parallel
work does not collide. Design references point to `docs/ARCHITECTURE.md`.

Test vocabulary: "harness" is `tests/integration/xmpp2-harness` as alice,
"peer" is `tests/integration/peer.py` (bob, carol, or alice on another
resource such as `alice@localhost/phone`), server is `tests/server/run.sh`.
Every integration test also runs once with `PRPL=prpl-jabber` where that
makes sense, to document the before/after difference.

## Test contract (fixed by the tech lead)

| ctest label | Needs | Runs in |
|---|---|---|
| `unit` | nothing, no network | distro build containers (Debian 13, Ubuntu 24.04, Fedora) |
| `smoke` | pidgin + xvfb | CI host job |
| `integration` | podman Prosody | CI host job; exit 77 means skipped |

`tests/unit/` is owned by the engineer of each feature (unit tests ship in the
same change as the code). The rest of `tests/` is owned by QA. Tests assert
only on `xmpp2*` debug categories.

## Dependency graph

```
M0 scaffold --> M1 prune + hooks --+--> M2 carbons ------+
                                   +--> M3 MAM account --+--> M4 MAM rooms --+
                                   +--> M5 receipts+markers                  |
                                   +--> M6 correction                        +--> M10 SM resume --> M12 v1
                                   +--> M7 HTTP upload                       |
                                   +--> M8 migration                         |
                                   +--> M9 SM fixes ---------------------------+
M0 --> M11 packaging + CI (any time after M0)
```

## Parallel waves and file ownership

| Wave | Milestones in parallel | Shared files (conflict policy) |
|---|---|---|
| 1 | M0, then M1 (one owner, sequential) | everything |
| 2 | M2, M3, M5, M6, M7, M8, M9, M11 | `ext/ext.c` registry table and `CMakeLists.txt` source list: one line each, append only, rebase trivially. `namespaces.h` is pre-filled in M1; `x2stream.h` has no per-module fields (modules keep their state in the `priv[]` slot of their registry position via `x2_ext_get_priv()`), so no wave-2 milestone edits either |
| 3 | M4 (after M3), M10 (after M3 and M9, and after wave 2 has merged) | M10 owns `jabber.c`/`jabber.h` exclusively |

Wave-2 ownership:

| Milestone | Owns | Touches outside own files |
|---|---|---|
| M2 | `ext/carbons.c`, `core/carbon_parse.c` | none |
| M3 | `ext/mam.c`, `ext/statefile.c`, `core/mam_proto.c`, `core/store.c` | none |
| M5 | `ext/receipts.c`, `ext/markers.c`, `core/receipt_parse.c` | none |
| M6 | `ext/correct.c`, `ext/correct_cmd.c`, `core/replace_parse.c`, `core/corrlog.c` | none |
| M7 | `ext/upload.c`, `ext/upload_xfer.c`, `core/upload_proto.c` | `libxmpp.c` (5 `prpl_info` pointers: send_file, new_xfer, can_receive_file, chat_send_file, chat_can_receive_file) |
| M8 | `ext/migrate.c` | `jabber.c` `jabber_actions()` (one entry) |
| M9 | `stream_management.c/.h` | none |
| M11 | `debian/`, `packaging/`, `.github/`, `README.md` install section | none |

## M0: scaffold builds and loads (done)

Scope: CMake build, `xmpp2_internal.h`, id/name/prefs/caps-file/cmd
renames, `-fvisibility=hidden`, smoke and baseline harness.

Acceptance:
- `cmake -B build && cmake --build build` succeeds with `-Wall -Wextra` on
  Debian 13 (libpurple 2.14.14) and Ubuntu 24.04 (2.14.12).
- `nm -D --defined-only build/libxmpp2.so` prints only `purple_init_plugin`.
- `tests/smoke/pidgin-load.sh` passes: Pidgin probes both `prpl-jabber`
  and `prpl-xmpp2`, both appear in the Add Account protocol list, and the
  debug log has no "cannot register existing type" or plugin load error.
- `PRPL=prpl-xmpp2 PLUGIN_DIR=build tests/integration/test_basic.sh` passes.
- A prpl-jabber account and an xmpp2 account (different JIDs) are connected
  at the same time in one Pidgin; both exchange messages.

## M1: prune and hook layer (single owner) (done)

Scope (ARCHITECTURE 3, 5, 6):
- Delete `google/`, `jingle/`, `bosh.c`, `auth_cyrus.c`, `auth_digest_md5.c`
  and every branch using them; remove the BOSH URL account option and media
  prpl ops. Drop `XMPP2_CYRUS_SASL` from CMake.
- `src/xmpp2.map` version script, `--no-undefined`, CI symbol check script.
- `_()` gettext fallback to the `pidgin` domain; caps node and XEP-0092
  name.
- Rename the inherited debug category `jabber` to `xmpp2` mechanically
  (all files, one commit, no other change in it).
- `ext/ext.c/.h` registry, `ext/x2stream.h` with shared state and one
  `priv[]` slot per module (M1.1),
  `ext/msgctx.c` (X2Msg build and deliver), `message.c` delivery takes the
  context, `dir=OUT` path writes `SEND | REMOTE_SEND`.
- Login chain: own bare-JID `disco#info`, `pre_presence` and
  `session_ready` hooks.
- Outbound: `origin-id` UUID used as stanza id.
- All v1 namespaces in `namespaces.h`.
- `core/sid.c`, `core/forward.c`, `core/dedup.c` with GTest unit tests;
  `tests/unit/` wired into `ctest` with label `unit`; existing smoke and
  integration scripts registered under labels `smoke` and `integration`.
- Harness extensions needed by wave 2 (do them here, once):
  - `--userdir DIR` that persists across runs (state file and logs survive a
    restart); `--log txt` enables IM and chat logging in text format.
  - event lines `EV <kind> conv=<name> who=<jid> flags=<hex> mtime=<epoch> <text>`
    for every conversation write, including system and sent lines.
  - commands `join ROOM NICK`, `groupsend ROOM TEXT`, `correct JID TEXT`,
    `upload JID PATH`, `focus JID` (sets `unseen-count` 0 and emits
    `PURPLE_CONV_UPDATE_UNSEEN`), `logcount JID TEXT N`, `expect-ev ...`.
- Peer extensions: `--resource`, `raw XML` (send a hand-written stanza, for
  forged carbons and MAM results), `receipts on|off`, `markers on|off`,
  `upload PATH`.

Acceptance:
- All M0 acceptance still passes; `git grep -i 'google\|bosh\|cyrus\|jingle' src`
  only finds comments slated for removal (target: none).
- `ctest -L unit` passes in under 5 s without network; `ctest -L integration`
  exits 77 (skip) when podman is unavailable.
- No debug line uses the category `jabber`; all inherited lines log as
  `xmpp2`.
- Every outgoing `<message>` carries `<origin-id xmlns='urn:xmpp:sid:0' id=X>`
  with `X` equal to the stanza `id` (peer prints raw stanza).
- Libpurple debug log shows the order: roster result, `pre_presence`, initial
  presence, `session_ready`.
- Dedup unit tests: a message without origin-id or trusted stanza-id gets
  no key; the stanza `@id` is never a key (M1.1).
- `make`-time warning count does not increase versus M0.

## M1.1: review hardening (before wave 2) (done)

Scope (ARCHITECTURE 1.2, 5, 6, 7.3): `server_info` only for trusted disco
sources (own domain, own server items, own bare JID; `account_info` folded
into it); `priv[]` slots replace per-module pointers in `x2stream.h`; no
`I:` dedup keys; `<forwarded><delay>` before the inner delay; `x2_msg_dup()`
and `x2_msg_redeliver()` define `X2_DEFERRED` ownership; live messages get
an archive, stanza-ids trusted only for archives that advertised sid/mam;
MUC PM detection from the muc#user hint; `message.c` takes delays from the
context only; SPDX headers on new files; `XMPP2_SANITIZE` CMake option.

Acceptance: `ctest -L unit` green on a normal and on an `XMPP2_SANITIZE=ON`
build, `test-msgctx` clean under valgrind.

## M2: carbons (XEP-0280) (done)

Status: done. `ext/carbons.c`, `core/carbon_parse.c`; unit tests
`test_carbon_parse` (forged cases 1 to 3) and `test_carbons` (module in the
real pipeline); integration `test_carbons.sh` and `test_carbons_off.sh`.
Cases 2 and 3 are unit-only: a peer cannot forge the outer `from`. The
module calls `x2_ext_carbons_settled()` once per stream (dispatched to the
`carbons_settled` hooks since M3). No carbons private/no-copy hint is added to our
sends: ARCHITECTURE specifies none and the prpl cannot know that a message
is, say, end-to-end encrypted.

Acceptance:
- Harness online, peer `alice/phone` sends "c1" to bob: harness shows
  `EV sent conv=bob@localhost flags` containing `REMOTE_SEND`, text "c1",
  exactly once, in the bob conversation, logged once.
- bob sends "c2" while harness and alice/phone are online: harness shows it
  once as incoming.
- Forged carbons, each sent by peer `raw`; for each: nothing displayed,
  `xmpp2-carbons` debug line says forged carbon dropped:
  1. outer `from='bob@localhost'` wrapping `<sent>`;
  2. outer `from` our bare JID (via a server-side test hook or a unit test
     on `core/carbon_parse.c` where a peer cannot forge the outer `from`),
     `<sent>` whose inner `from` is `bob@localhost`;
  3. same, `<received>` whose inner `to` is `carol@localhost`.
  Cases 2 and 3 are mandatory as `unit` tests and as integration tests
  where the server allows.
- Server without carbons (disable `mod_carbons` via a test config switch):
  login succeeds, no enable IQ sent.

## M3: MAM catch-up for the account archive (XEP-0313) (done)

Status: done. `ext/mam.c`, `ext/mam_sync.c`, `ext/statefile.c`,
`core/mam_proto.c`, `core/store.c`; new hooks `stream_closing` and
`carbons_settled` (ARCHITECTURE 5). Unit `test_mam_proto` (query building,
`<fin>`, forged results incl. 11b) and `test_store`; integration
`test_mam.sh` (items 1 to 7, 11a, 13), `test_mam_bulk.sh` (8, 9, 16),
`test_mam_recovery.sh` (10, 12, 14, 15, 17). Item 17 runs as "corrupt
cursor": Prosody keeps every id for a week, so the skip of the old cursor id
is not reachable there; the cursor message itself may show once more at the
`cursor_ts` boundary (ARCHITECTURE 7.2). Item 16: pages 1 to 19 are shown,
then the newest page after the notice (2000 of 2500 messages). Prosody
answers an unknown `after` id with an empty page, not `item-not-found`; the
`ids` probe covers that.

Acceptance (all with persistent `--userdir`):
1. First run of a fresh account (default `mam_initial_days=1`): messages bob
   sent in the last day are shown, older ones are not. First run of a
   cloned account (`initial=cursor-only`): nothing shown; state file has
   `cursor`. State file path is
   `<userdir>/xmpp2/<escaped full username>.state`, directory mode 0700.
2. Harness offline; bob sends m1..m3 with 2 s gaps. Harness connects: three
   incoming events in bob's conversation, in order, flags include
   `DELAYED`, `mtime` within 2 s of the send times, each logged once.
3. Restart with no new traffic: zero history events.
4. Harness offline; `alice/phone` sends "p1" to carol: on connect, outgoing
   `REMOTE_SEND` "p1" in carol's conversation.
5. Harness online; alice/phone sends "p2" (sent carbon, no stanza-id on
   Prosody). Restart harness: "p2" is not shown again (ring dedup).
6. Harness sends "h1" to bob, quits, restarts: "h1" not shown again.
7. Offline storage and MAM overlap (Prosody `mod_offline` on): offline
   message shown exactly once.
8. 250 messages while offline (page size 100): all 250 shown, in order,
   three pages in the debug log.
9. Live during catch-up: peer sends "live1" right after harness signs on
   while sync of 250 messages runs: "live1" shown once, after the 250.
10. Corrupt the `cursor` in the state file: catch-up falls back to
    `start=cursor_ts`, no error dialog, no duplicates of pre-cursor messages.
11. Forged MAM results, nothing displayed for each:
    a. `raw` from bob with `<result>` and a random queryid;
    b. (unit test on the inner check, since a peer cannot forge the outer
       `from`) account-archive result whose inner `from` and `to` are both
       foreign JIDs.
12. Server without MAM: login works, behaviour equals M1.
13. Ordering: debug log shows the carbons enable IQ result before the first
    MAM query IQ.
14. Watchdog: delay MAM responses (test hook or a server module that stalls
    the query) for 35 s: after about 30 s the archive goes `LIVE`, queued
    live messages appear, one "history incomplete" notice is shown.
15. Teardown during sync: kill the connection while live messages are
    queued: those messages are shown before the account goes offline.
16. Page cap: 2500 messages while offline: at most 20 pages fetched, the
    newest page shown, one "older history skipped" notice per affected
    conversation.
17. item-not-found retry with `start=cursor_ts`: the message whose id equals
    the old cursor is not shown again.
- Unit: `mam_proto` query building (with and without `after`/`start`),
  `<fin>` parsing incl. missing `<last>`, `store` round-trip, atomic write,
  corrupt file yields empty state plus a warning.

## M4: MAM for rooms (done)

Status: done. `ext/mam_muc.c` (new), `ext/mam.c` and `ext/mam_sync.c`
refactored to one `X2MamArchive` per archive (account and each joined
room), `core/mam_proto.c` (`x2_mam_room_result_check()`,
`x2_mam_room_start()`); hooks `chat_joining` and `chat_join_presence`
(`ext/ext.h`), `jabber_chat_send_join()` split out of `jabber_join_chat()`
(`chat.c`), and no `chat->joined` reset on a nick change (`presence.c`).
Unit `test_mam_muc` (room result checks incl. item 10, first-query policy);
integration `test_mam_muc.sh` (items 1, 2, 5, 6, 7, 8, 10, plus the
prpl-jabber record: it shows the 5 legacy lines again on rejoin),
`test_mam_muc_bulk.sh` (items 3, 9 and the room watchdog),
`test_mam_muc_legacy.sh` (item 4, profile `nomam`). Item 9 uses 600
messages: room pages are 50, so pages 1 to 9 are shown, then the notice and
the newest page (as M3 item 16). Item 10's "inner `type='chat'`" half is a
unit test: Prosody never archives such a message in a room; the
integration test covers a result relayed by an occupant (outer `from` is
`room/nick`). Peer primitive `groupsendmany` added.

Acceptance:
1. carol posts r1..r5 in `test@conference.localhost` while alice is not in
   the room; harness joins: five messages, in order, `DELAYED`, once.
2. Leave and rejoin with no new traffic: zero history messages (with
   prpl-jabber the same test shows legacy history again: record it).
3. Cursor older than `mam_muc_threshold_days`: only the last 50 messages
   plus one "older history skipped" system line.
4. Room with MAM disabled: legacy history behaviour unchanged.
5. Own message sent from alice/phone into the room while harness was away:
   shown once, attributed to alice's nick.
6. MUC private message via MAM opens a conversation with the occupant full
   JID.
7. Join presence carries `<history maxchars='0' maxstanzas='0'/>` for MAM
   rooms (peer or server log).
8. Nick change (`/nick`) after joining: no new room MAM query.
9. Cursor fresh but more than 10 pages behind: last page plus one "older
   history skipped" line.
10. Spoofed room result: a room-archive result whose inner `from` bare JID
    is not the room (unit test on the inner check) is dropped; a room result
    with inner `type='chat'` is still delivered into the room, never as a
    1:1 conversation.

## M5: receipts and chat markers (XEP-0184, XEP-0333) (done)

Status: done. `ext/receipts.c`, `ext/markers.c`, `ext/peerutil.c` (shared
policy and notice helper), `core/receipt_parse.c`; unit test
`test_receipt_parse`; integration `test_receipts.sh` and `test_markers.sh`
(the peer gained `--feature NS` to advertise caps; receipts need a
subscription of the contact to us, which the tests set up through a second
alice resource, since the harness cannot approve subscription requests).
Policy beyond the list: requests and `markable` are skipped when the
contact's caps are known and lack the namespace, and for room occupants; an
answer from a JID we did not ask, or for an id we did not send, is ignored.

Acceptance:
- Outgoing 1:1 messages carry `<request xmlns='urn:xmpp:receipts'/>` and
  `<markable xmlns='urn:xmpp:chat-markers:0'/>`; groupchat ones carry
  neither.
- bob (roster contact) sends with a receipt request: peer receives
  `<received id=...>` for it. A non-roster sender gets none. A MAM-fetched
  or carbon-copied message triggers none.
- bob sends a markable message, harness `focus bob@localhost`: peer receives
  exactly one `<displayed id=...>` for the newest message; a second focus
  without new messages sends nothing.
- bob acknowledges a harness message: signal `xmpp2-receipt` fires (debug
  line); with the notices option on, one system line, not logged.
- Caps advertise both namespaces (peer `disco`).

## M6: message correction (XEP-0308) (done)

Status: implemented (ARCHITECTURE 7.6). Tests: `tests/unit/test_replace.c`
(element parse/build, sender identity, marking, bounded log) and
`test_correct.c` (module in the real pipeline: marker, foreign and unknown
ids, room nick and occupant-id, outbound bookkeeping), and
`tests/integration/test_correct.sh` (1:1, room, `/correct`, caps, offline
delivery). The peer gained `bind NAME REGEX` and `${NAME}` expansion to
compare ids across stanzas.

Acceptance:
- bob sends "teh", then a correction "the" referencing it: harness shows
  "the" with the "corrected:" marker.
- bob sends a correction referencing a message id from carol: shown as a
  normal message without the marker.
- Harness `correct bob@localhost fixed`: peer receives a message with
  `<replace id=...>` equal to the id of the harness's previous message.
- Caps advertise `urn:xmpp:message-correct:0`.

## M7: HTTP File Upload (XEP-0363) (done)

Acceptance:
- `upload bob@localhost /path/file.png` (1 MiB): xfer completes; peer
  receives a body that is an `http(s)://` URL with matching `x:oob`; a GET
  of that URL returns identical bytes (sha256).
- Upload to a room: room members receive the URL.
- File above `max-file-size`: xfer fails before any network request with a
  clear error.
- Server without upload component: falls back to SI (upstream behaviour).
- Unit: PUT request building; header values containing CR/LF are rejected;
  non-allowed slot headers are dropped.

Status: done. Unit `test-upload` (core), integration `test_upload.sh`
(contact, room, size limit, http opt-in, discovery) and
`test_upload_fallback.sh` (profile `noupload`). The test server serves plain
http, so those tests set the account option `allow_plain_http_upload`.
Not done: XEP-0363 v0.2 (`urn:xmpp:http:upload`) services. v0.2.0 replaced
the whole-file-in-memory PUT with a streaming client (see "v0.2: streaming
upload" below).

## v0.2: streaming upload with progress (done)

`ext/upload_put.c` (HTTP/1.1 PUT client over `purple_proxy_connect` and
`purple_ssl_connect`) and `core/upload_http.c` (accounting, progress steps,
response parser) replace the v0.1.0 PUT through libpurple's fetch API.
Acceptance and evidence:
- 50 MiB sparse file to a contact: byte for byte (sha256), peak RSS of the
  harness grows by less than 16 MiB (`rss-reset` / `rss-check`, VmHWM), also
  against a stub that reads at 16 MiB/s (backpressure). No 100 MiB cap; the
  server's `max-file-size` is the limit.
- Progress: `EV xfer-progress` lines (harness transfer UI ops) start at 0,
  never go back and end at the size, 100 steps for 50 MiB.
- Cancel mid-upload (as the transfer window's Cancel), sign-off mid-upload
  and account removal mid-upload close the connection; the stub sees the
  client go after a fraction of the file.
- 500, a redirect (not followed, one request) and a 413 sent while the body is
  still written (read at once, upload stops after about 256 kB) fail with a
  clear message. `noupload` fallback unchanged.
- https: `test_upload_https.sh` runs Prosody with `https_ports` and the test
  certificate (`XMPP2_UPLOAD_HTTPS=1`), uploads 20 MiB without the plain http
  option and downloads it again. Limit: an untrusted certificate makes
  libpurple ask the user (a UI request) and the headless harness cannot answer
  while an upload waits, so the refusal is not covered by a test; it is
  libpurple's own verification, not ours.
- Unit `test-upload_http` (accounting with partial writes, progress steps,
  response parsing incl. 1xx and garbage, status classes, TLS decision from
  the URL).
Test server additions: `XMPP2_UPLOAD_LIMIT` (bytes) and `XMPP2_UPLOAD_HTTPS=1`
for `tests/server/run.sh`; harness: `--proxy HOST:PORT`, `xfer-cancel-at`,
`rss-reset`, `rss-check` (`tests/integration/harness_cmds_xfer.c`);
`tests/integration/upload_stub.py` (CONNECT proxy that fakes the upload
server).

## M8: migration from prpl-jabber (done)

Status: implemented (ARCHITECTURE 10). Tests: unit `test-migrate_map` (option
mapping, list value check, username equality) and integration
`test_migrate.sh`: seeded `accounts.xml`/`blist.xml` with an enabled original
(saved password, alias, options, buddies, bookmark) and a disabled one
(proxy, no password); the harness runs the prpl action (`action`, `answer`),
the clone logs in and shows no history (hist1 in the archive, new1 live), the
state file is `initial=cursor-only`, logs join `logs/jabber/<user>/`, a second
run changes nothing, the Tools plugin action copies with no connected account,
the startup offer (harness `--libpref` test hook, hooks builds only): no
dialog by default, Not now asks again, Never persists in `prefs.xml`, both
actions work after Never; and, when pidgin and xvfb-run exist, a real Pidgin
(UI id `gtk-gaim`) makes the offer. Not done: no human clicked the Pidgin
dialog (the test reads its debug log); the Pidgin account window is not
refreshed by hand after the copy (libpurple's account-added and enabled
signals do it).

Acceptance (Pidgin under Xvfb with a prepared `accounts.xml` and `blist.xml`,
or the harness calling `x2_migrate_run()` through a test command):
- In Pidgin, with one prpl-jabber account and no xmpp2 account, the offer
  appears once; "Copy" creates an xmpp2 account with the same username,
  password, alias, resource, connection security and port; the original
  remains, disabled.
- In the harness (UI id not `gtk-gaim`) no dialog appears at startup; the prpl
  action and the Tools plugin action (no connected account needed) still
  perform the copy.
- An originally disabled prpl-jabber account yields a disabled clone and
  stays disabled.
- Room bookmarks (blist chats) of the original exist for the clone.
- Running the migration again creates nothing new.
- "Never" persists across restarts; "Not now" offers again next start.
- The clone's first connect displays no history (`initial=cursor-only`) and
  its logs land in the same `logs/jabber/<user>/` directory.

## M9: stream management fixes (done)

Status: implemented (ARCHITECTURE 7.8). Tests: `tests/unit/test_smstate.c`
(wraparound, exact trimming, batching, bounded queue) and
`tests/integration/test_sm.sh` (plain `<enable/>`, `<enabled/>` parsed,
XML console stanzas counted, sign-off report, 4 `<r/>` for 20
messages, harness `drop` with one unacked message: notice shown, bob gets
it exactly once, nothing resent). `<failed h>` trimming is unit tested and
logged; Prosody cannot be made to send `<failed h>` on enable, so there is
no integration case for it. Unacked messages are reported to the user
rather than resent (tech lead decision).

Acceptance:
- Peer `streamfeatures`-style check plus debug log: `<enable/>` sent
  (no `resume='true'` until M10, tech lead decision after review),
  `<enabled id max>` parsed and logged.
- Sending 20 messages in a burst produces at most 5 `<r/>` (was 20).
- Unit-style test of `h` arithmetic across 2^32 wrap.
- Kill the TCP connection (`ss -K` or podman network disconnect) while one
  message is unacked; after Pidgin's reconnect the message reaches bob
  exactly once (with MAM), and no stale IQ or presence is resent.
- `<failed h='N'>` trims exactly N stanzas (debug log).

## M10: silent reconnect with resumption (done, v0.2)

Design and limits: ARCHITECTURE 7.8.  Tests: `unit-smresume`,
`unit-smstate` (resumed h, wrap, incomplete queue) and
`integration-sm_resume` (drop and resume with a room, gap messages once
each way, no bind, no MAM catch-up, no carbons enable; deliberate sign-off
ends the server session; a session the server forgot gives `<failed/>`, the
usual connection error and MAM fills the gap). `integration-sm` keeps the
v0.1.0 path with the account option `sm_resume` off.

Acceptance:
- Drop the TCP connection for 5 s while connected: the account never shows
  offline in the UI, buddies keep their presence, joined rooms stay joined,
  debug log shows `<resumed>`; messages bob sent during the gap appear once.
- Drop longer than the server's `max`: falls back to a normal reconnect and
  MAM catch-up; nothing lost or duplicated.
- Messages typed during the gap are delivered once after resume.
- All earlier integration tests still pass.

## M11: packaging and CI (done, first release v0.1.0)

Acceptance:
- `dpkg-buildpackage -us -uc` on Debian 13 and Ubuntu 24.04 produces a
  package installing `libxmpp2.so` into the purple plugin dir; `lintian`
  has no errors.
- `rpmbuild -ba packaging/rpm/purple-xmpp2.spec` on current Fedora succeeds.
- GitHub Actions: build plus unit tests on the three distros, symbol check,
  integration suite on Debian 13 with the Prosody container, release-please
  with `include-commit-authors`.

## M12: v0.1.0 release (M1 to M9) (done, released 2026-11-20)

Acceptance:
- All milestone acceptance tests green in CI.
- Manual test pass in real Pidgin against Prosody and one ejabberd instance
  (ejabberd stamps stanza-ids differently; verify M3 tests 4 and 5).
- README: install, coexistence with prpl-jabber, migration, known limits
  (no visual ticks, no OMEMO, no A/V, no BOSH).

## M13: Pidgin ticks plugin `pidgin-xmpp2-ticks` (v0.2.0) (done)

Optional GTK 2 plugin in `pidgin-plugin/`, design in ARCHITECTURE 7.9. The
prpl gains one signal, `xmpp2-sent-message` (account, peer, id, body),
emitted while an outgoing 1:1 message with a body is sent.

Acceptance:
- A line sent from a Pidgin conversation of an xmpp2 account shows one tick
  after the contact's receipt and two after its `displayed` marker; a late
  receipt never takes two ticks back to one (`integration-ticks`: real
  Pidgin under Xvfb against Prosody, slixmpp peer answering both).
- Scrollback trimming, "Clear Scrollback" and closing the conversation drop
  the tracked lines; a late receipt then draws nothing. At most 200 lines
  per view, least recently used dropped (`unit-tickmap`, `unit-tickbuf`).
- Pidgin loads the plugin with and without prpl-xmpp2 installed, without
  GLib criticals or signal errors (`smoke-ticks-load`); the plugin connects
  to the prpl signals lazily and forgets them when the prpl unloads.
- Only `purple_init_plugin` exported (`unit-exports-ticks`).
- Packages: `pidgin-xmpp2-ticks` .deb and RPM subpackage, depending on
  `pidgin` and the same `purple-xmpp2` version; `purple-xmpp2` itself has no
  GTK dependency.

## M14.1: MUC self-ping (XEP-0410) (done)

Design in ARCHITECTURE 7.10. Module `ext/selfping.c`, pure decisions in
`core/selfping.c`. No inbound-chain position (it observes stanzas through the
`jabber-receiving-xmlnode` and `jabber-receiving-iq` signals).

Acceptance:
- A joined room with no stanza for the idle interval (10 minutes; test hook
  `XMPP2_TEST_SELFPING_SECS`) gets an IQ ping to our own occupant JID; a
  result, service-unavailable or feature-not-implemented leaves it alone
  (`integration-selfping`).
- A room with traffic is never pinged; a room that was left is not pinged.
- not-acceptable or item-not-found from the occupant, or an error from the
  room or its service, rejoins the room with its stored settings, shows one
  "Rejoined room after a lost connection" notice, and the MAM catch-up
  delivers what was missed while we were gone (`integration-selfping` drops
  our occupant on Prosody with `prosodyctl shell`).
- remote-server errors, other errors and timeouts do nothing; the room is
  asked again after another idle interval. Answers from other entities or
  occupants are ignored (`unit-selfping`).
- No ping while the transport is down (SM resumption); the clocks restart
  when it is back. Timers stop at sign-off; left rooms are forgotten.

## M14.2: room bookmark sync (XEP-0402, XEP-0048) (done)

Design in ARCHITECTURE 7.11. Module `ext/bookmarks*.c`, pure parsing and
building in `core/bookmarks.c`. No inbound-chain position (it uses a PEP
notification handler and libpurple blist signals). Account options
`sync_bookmarks` (default on) and `bookmarks_group`.

Acceptance:
- Bookmarks published by another device become saved chats of the account
  (group "Bookmarks", name as alias, nick, password, Pidgin's `gtk-autojoin`
  flag), auto-join rooms are joined once, a chat that exists only locally is
  published (`integration-bookmarks`, `unit-bookmarks`).
- A bookmark added, changed or retracted elsewhere shows up, updates or
  disappears live, and our own publish echoed back by the server changes
  nothing and publishes nothing (`integration-bookmarks`).
- Adding, renaming, changing auto-join and removing a saved chat publish and
  retract with publish-options (persist, max items, whitelist)
  (`integration-bookmarks`).
- A synced chat whose bookmark was retracted while offline is removed at the
  next login; chats that never were bookmarks are never deleted; with the
  option off nothing is fetched or published.
- A server without PEP bookmarks uses the XEP-0048 private storage,
  preserving entries the plugin does not own (`integration-bookmarks_legacy`).
- Only data from our own bare JID is accepted; ids that are not plain room
  JIDs, over-long text and more than 500 entries are dropped
  (`unit-bookmarks`).

## M14.3: Fallback Indication (XEP-0428) (done)

Status: implemented as a pure helper (ARCHITECTURE 7.12) for the message
reference features M14.4 to M14.7. No user visible behavior on its own.

Acceptance:
- `x2_fallback_strip()` removes exactly the code point ranges marked for the
  given extension, whole body without range, and leaves other extensions'
  fallbacks and text alone (`tests/unit/test_fallback.c`).
- Invalid ranges (inverted, past the end, non-numeric, signed, huge) and
  invalid UTF-8 never cut text; multi-byte and combining characters are
  counted in code points.

## M14.4: Message reactions (XEP-0444) (done)

Status: implemented (ARCHITECTURE 7.13). New module `msgref` (one registry
entry for all of M14.4 to M14.7), `corrlog` gained the (conversation, id) ->
display name and excerpt table, `mam.c` gained `x2_mam_note_sent()`. Tests:
`tests/unit/test_msgref_parse.c` (emoji guard, parse, build, reaction log,
excerpts), `tests/unit/test_msgref.c` (module in the real pipeline, 1:1 and
room, replacement, stale, escaping), `tests/integration/test_msgref.sh`.

Acceptance:
- A bodyless `<reactions>` message from a contact no longer vanishes: a
  system line "bob reacted 👍 to: “hello”" appears in the conversation of
  the message (room: the room), once, also after an archive catch-up.
- A new set replaces the old one, a repeat is silent, an empty set shows
  "removed their reactions", a delayed older set is ignored, a target that
  is unknown shows "to a message".
- `/react 👍` in 1:1 and in a room sends `<reactions id=...>` with the
  origin-id or id (1:1) or the room's stanza-id (room) of the last message
  received; `urn:xmpp:reactions:0` is in disco and caps.

## M14.5: Message retraction (XEP-0424) and moderation (XEP-0425) (done)

Status: implemented (ARCHITECTURE 7.14), receive and `/retract`; sending a
moderation is not implemented. Tests: `unit-msgref_parse` (parse of the
current and experimental forms, build, fallback consistency), `unit-msgref`
(author checks in 1:1 and room, occupant-id, forged and genuine moderation,
escaping, once), `tests/integration/test_msgref.sh` (1:1, room, `/retract`,
caps; moderation only as the negative case, the test server has no
`mod_muc_moderate`).

Acceptance:
- A retraction by the author of a logged message writes "Alice retracted a
  message: “quote”" into the conversation; its fallback body is not shown;
  by another sender, or from the room itself without moderation, nothing is
  shown.
- A moderation from the room's bare JID writes "Message from X removed by
  moderator Y (reason): “quote”" into the room; from an occupant or in a 1:1
  conversation it is dropped.
- `/retract` sends the retract element with fallback and `<store/>` for the
  last message of ours (stanza-id in a room); caps advertise
  `urn:xmpp:message-retract:1`.

## M14.6: Message replies (XEP-0461) (done)

Status: implemented, receive only (ARCHITECTURE 7.15); sending replies is
not implemented (no UI to pick a message). Tests: `unit-msgref_parse` (reply
parse, unquote, body setter), `unit-msgref` (known, unknown and foreign
originals, code points, XHTML, correction order, room),
`tests/integration/test_msgref.sh`.

Acceptance:
- A reply with a `urn:xmpp:fallback:0` quote shows the quote cut and one line
  `↪ Alice: “quote”` of the referenced message (from the log, else from the
  fallback text) before the reply text.
- A reply to an unknown message without fallback is shown unchanged; a
  fallback with an invalid range is not cut; the quote only comes from the
  conversation of the reply; markup in the quoted text is not interpreted.

## M14.7: Occupant id (XEP-0421) for message references (done)

Status: implemented (ARCHITECTURE 7.16). The author identity of corrections
moved into one function, `x2_correct_sender()`, that corrections,
retractions and reactions share. Tests: `unit-msgref` (one identity across a
nick change for all three, other occupant, absent on the original, ignored in
1:1, room without support), `unit-correct` (the helper),
`tests/integration/test_msgref.sh` (retraction after a nick change, only when
the test room advertises occupant-id).

Acceptance:
- In a room that advertises `urn:xmpp:occupant-id:0`, the same occupant
  under a new nick can correct, retract and replace its reaction set; an
  occupant that took the old nick cannot.
- In a room that does not advertise it, an `<occupant-id/>` is ignored and
  the nick decides, for all three; existing correction behavior is unchanged
  (`unit-correct`, `integration-correct`).

## M14.8: Displayed synchronization, outgoing (XEP-0490) (done)

Design in ARCHITECTURE 7.17. Helper `ext/mds.c` driven by the markers module,
pure builder `core/mds_proto.c`, account option `xmpp2_mds_sync`. Incoming
sync is not possible with libpurple 2 (no way to clear a conversation's
unread state from a prpl).

Acceptance:
- Focusing a 1:1 conversation publishes the newest trusted stanza-id of the
  chat to `urn:xmpp:mds:displayed:0` under the contact's bare JID with the
  XEP's publish-options; a second device reads back exactly that item
  (`integration-mds`).
- Focusing a room publishes the room's stanza-id under the room JID.
- The same id is never published twice; a newer message replaces the item;
  a second focus within 5 seconds is held back.
- Nothing is published with the account option off or when the account's
  disco#info lacks publish-options (`unit-mds_proto` for the payload).

## M14.9: Spam reporting with blocking (XEP-0377) (done)

Design in ARCHITECTURE 7.18. Module `spam` (`ext/spam.c`), builder
`core/spam_proto.c`, one new hook `buddy_menu` in the registry.

Acceptance:
- The buddy context menu has "Report Spam and Block" (or "Block as Spam"
  without server support for reports); `/spam` does the same in a 1:1
  conversation; both ask for confirmation, and Cancel sends nothing
  (`integration-spam`).
- Confirming sends one XEP-0191 block whose item carries a XEP-0377 spam
  report with the stanza-id of the contact's last message; the server
  blocklist then lists the JID and the libpurple deny list matches.
- A server without `urn:xmpp:reporting:1` receives a plain block, no report.
- The payload builder is unit tested (`unit-spam_proto`).

## M14.10: inline images from shared links (v0.3, done)

Design in ARCHITECTURE 7.19. A link to an image (HTTP Upload URL, XEP-0066
`jabber:x:oob`, or a bare `https` link) shows the picture in the conversation.

Acceptance:
- A message whose body is one image link (alone or with an equal OOB url) from
  a contact in the roster is shown as text first and as a follow-up
  `PURPLE_MESSAGE_IMAGES` line when the fetch is done; the same for our own
  message from another device (carbon, archive, `SEND | REMOTE_SEND`), for our
  own links (`SEND`) and with the original time and `DELAYED` for archive
  results (`integration-inline_images`).
- No picture, and no fetch, for a stranger, a link inside a sentence, a file
  that is not an image although named like one, an extension-less link,
  `aesgcm://`, and with the option off; rooms only with the rooms option
  (default off); an own message reflected by a room is shown.
- Size cap by account option (the head of a larger file is refused, the body
  is never read), 30 second deadline, redirects only to https, no gzip, no
  repeated `Content-Length`; magic bytes and header pixel size checked
  (`unit-inline_img`, `unit-http_get`).
- A catch-up of twelve links shows the newest ten pictures (two active, eight
  queued); signing off with fetches running is clean.
- Account options `inline_images` (on), `inline_images_rooms` (off),
  `inline_images_max_kib` (5120).

## M14.11: message styling (XEP-0393), receiving (v0.3, done)

Design in ARCHITECTURE 7.20. Strong (`*`), emphasis (`_`), strike through
(`~`), preformatted spans and blocks (graves) and quotations (`>`) in received
messages show as bold, italic, strike through, monospace and gray quoted text;
the directive characters stay visible.

Acceptance:
- The examples of the XEP render as specified and the invalid ones stay plain,
  including nesting, lazy matching, white space rules (Unicode), code spans
  that disable styling, blocks ended by the end of the parent block and nested
  quotations (`unit-styling`).
- A body without styling is shown exactly as before (the parser returns
  nothing and the text is escaped by `message.c`); a body with markup
  characters is escaped once, never twice, never as markup
  (`unit-styling`, `integration-styling`).
- `<unstyled/>`, XHTML-IM, error and headline messages are not styled; a
  correction is styled after its "corrected: " prefix; links with underscores
  stay intact (`integration-styling`).
- Account option `message_styling` (on); the feature `urn:xmpp:styling:0` is
  advertised exactly while it is on.
- Sending is unchanged (XHTML-IM from Pidgin's formatting).

## M14.12: Direct TLS via SRV (XEP-0368) (done)

`ext/directtls.c` (connect hook) and `core/srvmerge.c`; design in
ARCHITECTURE 7.21. Account option `direct_tls_srv` (default on).

Acceptance:
- Without a connect server, `_xmpps-client._tcp` and `_xmpp-client._tcp`
  are both resolved and tried in merged priority order, direct TLS first on
  a tie (`unit-srvmerge`, `integration-directtls` case 1).
- A dead target or a failed TLS handshake moves on to the next target
  (`integration-directtls` cases 2 and 3); a rejected certificate stops.
- SNI and certificate check use the XMPP domain, not the SRV target
  (case 4: target given as an address).
- Option off, connect server set, or old-style SSL: inherited path
  unchanged (case 5; every other integration test sets a connect server).
- XEP-0198 resumption reconnects through the same target logic (case 6:
  `drop` on the direct TLS socket, resumed over direct TLS).

## M14.13: SCRAM-SHA-256 and channel binding (done)

`ext/sasl_scram.c`, `core/scram.c`, `core/certbind.c`; design in
ARCHITECTURE 7.22. Replaces the inherited `auth_scram.c`.

Acceptance:
- RFC 5802 (SHA-1) and RFC 7677 (SHA-256) test vectors pass; channel
  binding and `y` flag vectors cross-checked with Python (`unit-scram`).
- tls-server-end-point values of ECDSA SHA-1/256/384 and RSA SHA-512
  certificates match `openssl x509 -outform DER | shaNNNsum`; Ed25519 and
  every truncation are refused (`unit-certbind`).
- Hostile server messages are refused: short or foreign nonce, iteration
  count outside 4096..1,000,000, `m=`, reordered or duplicate attributes,
  bad base64, wrong or missing server signature (`unit-scram`).
- Prosody 13: SHA-1 and SHA-256 keys log in (SCRAM-SHA-1 / SCRAM-SHA-256,
  `-PLUS` with `tls-server-end-point` where the SSL plugin exposes the
  peer certificate; libpurple's NSS plugin does not, then GS2 flag `n`),
  no binding offer, wrong password refused (`integration-scram`).

## M14.14: Client state indication (XEP-0352) (done)

`ext/csi.c` and `core/csi.c`; design in ARCHITECTURE 7.23. Account option
`csi` (default on).

Acceptance:
- With the server feature, away, extended away or idle sends `<inactive/>`
  once, back to available and not idle sends `<active/>`; Prosody's session
  shows the state (`integration-csi`, `unit-csi`).
- Nothing is sent while active on a fresh session, nor with the option off
  or without the server feature.
- After a XEP-0198 resumption the current state is sent again.

## Tech lead decisions (2026-11-19)

- MAM (XEP-0313) is the offline-messaging mechanism. Stream management v1
  means fixing upstream behaviour: batched acks, never resend the unacked
  queue blindly on a fresh session. Resumption is a best-effort silent
  reconnect (M10, last milestone, may slip to v0.2).
- Drop `google/`, `jingle/`, BOSH, Cyrus SASL and DIGEST-MD5 in M1.
- Receipts and chat markers: protocol, signals and an optional notice line in
  v1. No GTK tick UI in v1.
- MAM first sync: fresh accounts fetch 1 day (`mam_initial_days`, 0 means
  cursor-only). Cloned accounts use cursor-only (no replay of history
  prpl-jabber already logged).
- Migration: automatic offer only when the UI is Pidgin
  (`purple_core_get_ui()`). The copy is also the prpl action of every
  connected xmpp2 account (every UI) and, because Pidgin shows prpl actions
  only for a connected account, an action under Tools > Plugin Actions that
  needs no xmpp2 account (so it stays reachable after "Never"). Twins are
  detected on the bare JID. A clone of a disabled account stays disabled.
- Reviewer findings accepted: archive and carbon spoofing checks, MAM query
  after the carbons enable result, SYNCING watchdog and flush on teardown,
  stricter dedup keys, state file keyed by full username in a 0700 dir,
  inclusive-start skip on item-not-found, MUC `maxstanzas='0'` and once-per-join
  query, page cap with notice for the account archive.
- Inherited debug category `jabber` becomes `xmpp2` in M1.
- Target libpurple >= 2.14 (tested on 2.14.12, Ubuntu 24.04, and 2.14.14,
  Debian 13).
- No release PR is merged until every v1 milestone has passed QA; the tech
  lead gates the merge.
- M10 (stream resumption) is deferred to v0.2. v0.1.0 is M1 to M9, plus M11
  packaging and M12 release. MAM catch-up already covers reconnects.

## v0.2 backlog

- M10: stream resumption as a silent reconnect (XEP-0198 `resume`), done.
- OMEMO evaluation (XEP-0384), for example through the existing lurch plugin
  or a native module.
- Streaming HTTP upload from disk with progress (done, see below).
- A GTK plugin that draws receipt and marker ticks from the `xmpp2-receipt`
  and `xmpp2-marker` signals (done, M13).
- Later XEPs: displayed sync (0490), retraction (0424), reactions (0444),
  replies (0461), bookmarks 2 (0402), client state indication (0352).
