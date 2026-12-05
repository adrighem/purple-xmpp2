# purple-xmpp2 architecture

A libpurple 2.14 protocol plugin (`prpl-xmpp2`, `libxmpp2.so`) forked from
Pidgin 2.14.14's built-in jabber prpl, modernised for multi-device XMPP:
history catch-up (MAM), carbons, stream management, HTTP upload, receipts,
chat markers and message correction. It coexists with the built-in
`prpl-jabber` in the same Pidgin process.

Design priorities, in order: correctness of message delivery (never lose,
never duplicate), small diff against upstream for inherited code, new code in
small single-purpose files with the protocol logic unit-testable without a
running libpurple core.

## 1. Coexistence with the built-in prpl-jabber

Both plugins can be loaded at once. Everything that is process-global must be
distinct. Checked against the 2.14.14 sources:

| Namespace | Upstream value | Ours | Status / note |
|---|---|---|---|
| ELF symbols | `jabber_*` exported from `libjabber.so.0` | all hidden except `purple_init_plugin` | see 1.1 |
| Plugin id | `prpl-jabber` | `prpl-xmpp2` (`XMPP2_PRPL_ID`) | done in M0 |
| Plugin name (account dropdown) | `XMPP` | `XMPP (xmpp2)` | done in M0 |
| Slash commands `prpl_id` | `prpl-jabber` | `XMPP2_PRPL_ID` | done in M0 |
| Prefs root | `/plugins/prpl/jabber` | `/plugins/prpl/xmpp2` | done in M0 |
| Caps cache file in `purple_user_dir()` | `xmpp-caps.xml` | `xmpp2-caps.xml` | done in M0 |
| XEP-0115 caps node | `http://pidgin.im/` | `XMPP2_WEBSITE` | M1 (ver hash differs anyway; node should name the software) |
| XEP-0092 software version | `libpurple` | `purple-xmpp2 <version>` | M1 |
| GObject type names | `JingleSession`, `JingleContent`, `JingleRtp`, ... | none | Jingle dropped, see 3. `g_type_register_static` is process-global: a second registration of the same name fails and the type getter returns 0 |
| Signals, IPC (`jabber-receiving-xmlnode`, ...) | registered on the plugin instance | same names on our instance | no clash: purple signals are keyed by instance. Third-party plugins (carbons, lurch) look up `prpl-jabber` and will not attach to us, which is what we want. Semantics differ, see 1.2 |
| `uri-handler` for `xmpp:` | both connect | first connected account wins | acceptable |
| gettext domain | `pidgin` | `purple-xmpp2`, falling back to `pidgin` | see 2 |
| Log directory | `logs/jabber/<user>/` (from `list_icon`) | the same, by design | see 10 and 11 |

### 1.1 Symbol strategy

How libpurple loads us (`libpurple/plugin.c:257` and `:286`):
`g_module_open(filename, G_MODULE_BIND_LOCAL)`, i.e. `RTLD_LOCAL`. The
built-in `libxmpp.so` pulls `libjabber.so.0` in as `DT_NEEDED`, also in a
local scope. With `RTLD_LOCAL` neither object's symbols enter the global
scope, so in the normal case there is no clash at all.

That is not a guarantee: the dynamic linker resolves our undefined and
interposable references against the global scope first (executable, its
`DT_NEEDED` closure, anything loaded `RTLD_GLOBAL` or via `LD_PRELOAD`).
If `libjabber.so.0` ever lands there (a third-party plugin or a scripting
loader opening it globally), default-visibility `jabber_*` calls inside our
module would silently bind to the upstream implementation with a different
`JabberStream` layout. Mitigation, cheapest first:

1. `-fvisibility=hidden` (CMake `C_VISIBILITY_PRESET hidden`). Hidden
   symbols are bound at static link time, never through the PLT, so no
   interposition is possible in either direction. `PURPLE_INIT_PLUGIN`
   already marks `purple_init_plugin` `G_MODULE_EXPORT` (default visibility),
   so no source change is needed.
2. A linker version script `src/xmpp2.map`
   (`{ global: purple_init_plugin; local: *; };`) so nothing else can leak,
   including from future static helpers.
3. `-Wl,--no-undefined` so missing libpurple/glib/libxml2/libidn link
   dependencies fail at build time, not at `dlopen`.
4. CI check: `nm -D --defined-only libxmpp2.so` must list exactly
   `purple_init_plugin`.

`-Wl,-Bsymbolic` (currently in CMake) is redundant once 1 and 2 are in place;
harmless, may stay. We deliberately do not rename `jabber_*` in the sources:
that would touch every line of 25k lines of inherited code and destroy the
ability to diff and cherry-pick upstream security fixes.

### 1.2 Signals for third-party plugin authors

The inherited signals keep their names and signatures, but
`jabber-receiving-message` (`type, id, from, to, message`) now fires from
`jabber_message_deliver()`, after the inbound pipeline (6):

- `message` is the message to show: for a carbon or a MAM result that is the
  unwrapped inner `<message/>`, not the stanza on the wire. `from`/`to` are
  its attributes. Plugins that need the wrapper use `jabber-receiving-xmlnode`,
  which still sees every raw stanza.
- It never fires for stanzas a module consumed (`X2_CONSUMED`: forged
  carbons and MAM results, duplicates, receipt/marker-only control
  messages). A deferred message (`X2_DEFERRED`, e.g. queued during a MAM
  catch-up) fires once, when it is finally delivered.
- Returning TRUE still suppresses the delivery.

## 2. Build and compat headers

- CMake, one `MODULE` target `xmpp2` producing `libxmpp2.so`, installed to
  `pkg-config --variable=plugindir purple`.
- `internal.h` is not installed by libpurple. `src/xmpp2_internal.h` replaces
  it with only what the sources use: system includes, `glibcompat.h`,
  `_()`/`N_()`, `XMPP2_PRPL_ID`, `XMPP2_WEBSITE`. Every `#include "internal.h"`
  is rewritten once (done in M0). No other private libpurple header is
  needed (`glibcompat.h` is installed).
- Translations: `_()` becomes a static inline `x2_gettext()` that tries
  `dgettext("purple-xmpp2", s)` and, when that returns `s` unchanged, falls
  back to `dgettext("pidgin", s)`. All inherited strings are translated for
  free by the distro's Pidgin catalogs; only new strings need our own `.po`.
- Dependencies: libpurple >= 2.14 (Ubuntu 24.04 ships 2.14.12, CI must
  cover it), glib 2.x, libxml2, libidn (stringprep). No farstream, no
  gstreamer, no cyrus-sasl.

## 3. Kept and dropped upstream code

Dropped in M1 (all deletions plus compile fixes, no behaviour change for
features we keep):

| Code | Lines | Why |
|---|---|---|
| `google/` (gmail notify, Google roster ext, Google session, relay, jingleinfo) | ~1.8k | Google Talk XMPP is gone. Pure dead weight and 86 `googletalk` branches in core files |
| `jingle/` and `initiate_media`/`get_media_caps` | ~3.7k | GType name clash with the built-in prpl (see 1). No DTLS-SRTP, so it does not interoperate with Conversations, Dino or Gajim calls anyway. Drags in farstream/gstreamer. Users who need Pidgin A/V keep prpl-jabber |
| `bosh.c` (XEP-0124/0206) | ~1.1k | Niche for a desktop client; Gajim does not do BOSH either. Removing it leaves one transport (TCP+TLS) in `jabber.c`, which the SM reconnect work (M10) needs |
| `auth_cyrus.c` and every `HAVE_CYRUS_SASL` branch | ~0.7k | Optional dep plus `#ifdef` noise in `jabber.c`, `auth.c`, `jabber.h`. GSSAPI users keep prpl-jabber |
| `auth_digest_md5.c` | ~0.3k | Obsoleted by RFC 6331; modern servers disable it |
| `auth_scram.c`, `auth_scram.h` (v0.3) | ~0.7k | Replaced by `ext/sasl_scram.c` and `core/scram.c` (SCRAM-SHA-256, channel binding, stricter parsing; 7.22) |
| `win32/`, `Makefile.*` | | Linux-only packaging (deb, rpm, source) |

Kept: core stream, SASL PLAIN, roster, presence,
MUC, disco, caps, PEP (avatar, mood, tune, nick), vCard, ad-hoc commands,
in-band registration, XHTML-IM, BoB smileys, attention, ping, blocking
(XEP-0191), stream management (audited and fixed, see 7.8).

Kept for now, candidate for removal later: SI file transfer
(`si.c`, `ibb.c`, `oob.c`, XEP-0096/0065/0047/jabber:iq:oob). It is mostly
dead in modern clients, but it is the only way to talk files with other
Pidgin/Psi users and removing it touches `jabber.c`, `buddy.c`, `disco.c`.
`send_file` goes to HTTP upload first and falls back to SI only when the
server has no upload service.

## 4. Module layout

```
src/
  xmpp2_internal.h      NEW  compat for internal.h, ids, gettext fallback
  xmpp2.map             NEW  linker version script
  libxmpp.c             MOD  plugin info, prpl_info; calls x2_ext_* registry
  jabber.c jabber.h     MOD  hook calls (M1), Google/BOSH/Cyrus removal,
                             SM reconnect (M10)
  message.c message.h   MOD  delivery takes an X2Msg context (M1)
  chat.c                MOD  room disco before join, MAM-aware history (M4)
  disco.c               MOD  account bare-JID disco, server item features hook
  stream_management.c   MOD  fixes (M9), resume (M10)
  namespaces.h          MOD  all v1 namespaces added up front in M1
  (other upstream files: include swap only)
  ext/                  NEW  feature modules: libpurple glue, one file per XEP
    ext.c ext.h         hook registry and inbound/outbound pipeline driver
    x2stream.h          per-stream shared state plus one opaque slot per module
    msgctx.c msgctx.h   X2Msg: build, classify, deliver to message.c
    carbons.c           XEP-0280
    mam.c               XEP-0313 hooks, result checks, dedup
    mam_sync.c          XEP-0313 catch-up state machine, one per archive
    mam_muc.c           XEP-0313 rooms: disco before join, history, join
    statefile.c         persistence glue: path, debounce, account-removed
    receipts.c          XEP-0184
    markers.c           XEP-0333, and the focus trigger of mds.c
    mds.c               XEP-0490 outgoing: state, publication (called from markers.c)
    peerutil.c          caps policy, subscription gate, notice line (receipts, markers)
    correct.c           XEP-0308 inbound check, marker, outbound hook, and
                        the author identity shared with msgref (7.16)
    correct_cmd.c       /correct command
    msgref.c            XEP-0444 reactions, XEP-0424/0425 retraction and
                        moderation, XEP-0461 replies: inbound hook,
                        bookkeeping, outbound hook
    msgref_retract.c    who may retract or moderate, and the notice (7.14)
    msgref_text.c       texts of the notices (escaping, gettext)
    msgref_show.c       notice into a conversation, display names
    msgref_cmd.c        /react and /retract commands
    upload.c            XEP-0363 (PurpleXfer glue)
    inlineimg.c         inline images from shared links (policy, queue, show)
    styling.c           XEP-0393 body_html hook, option, disco feature
    httpget.c           bounded HTTP GET over libpurple TLS (used by inlineimg)
    migrate.c           clone prpl-jabber accounts
    selfping.c          XEP-0410 timer, ping, rejoin
    bookmarks.c         XEP-0402/0048 module: hooks, blist signals, reconcile
    bookmarks_net.c     bookmark fetch, publish, retract (PEP and private XML)
    bookmarks_blist.c   bookmarks as PurpleChat nodes
    spam.c              XEP-0377 reports with XEP-0191 blocks: buddy menu, /spam
    directtls.c         XEP-0368 SRV lookups and direct TLS connect (7.21)
    csi.c               XEP-0352 client state indication (7.23)
    sasl_scram.c        SASL SCRAM mechanisms, replaces auth_scram.c (7.22)
  core/                 NEW  pure logic: glib + xmlnode.h only, no purple core,
                             no connection, no UI. Unit tested.
    sid.c               XEP-0359 stanza-id (with by check) / origin-id
    forward.c           XEP-0297 unwrap, XEP-0203 delay parse
    jid.c               bare-JID helpers (bare part, equality) used by the others
    carbon_parse.c      classify carbon, reject forged
    mam_proto.c         build query (form + RSM), parse <result>, <fin>
    dedup.c             bounded LRU set of message keys
    smstate.c           XEP-0198 counters (mod 2^32), bounded unacked queue
    store.c             GKeyFile archive state: cursors and key rings
    receipt_parse.c     receipts and markers element parse/build
    replace_parse.c     correction element parse/build, sender identity, marker
    corrlog.c           bounded (conversation, id) -> author log, last sent id,
                        and (conversation, id) -> display name and text excerpt
    msgref_parse.c      reactions, retraction/moderation, reply parse/build,
                        text excerpt for quoting
    reactlog.c          bounded reaction set per (conversation, message, sender)
    fallback.c          XEP-0428 fallback ranges: strip them from the body
    upload_proto.c      slot request/response, HTTP PUT request, status line
    selfping.c          XEP-0410 answer classification, idle timing
    bookmarks.c         XEP-0402/0048 parse and build, text bounds, publish-options
    mds_proto.c         XEP-0490 PEP publication with publish-options
    msg_order.c         bodyless messages that must keep archive order (mam)
    pep_publish.c       <publish-options/> form shared by bookmarks and MDS
    spam_proto.c        XEP-0191 <block/> with XEP-0377 <report/> builder
    http_get.c          GET request, response head, chunked body, redirects
    http_rx.c           receiver of one GET response (status, caps, end)
    inline_img.c        image link classifier, magic-byte and size sniffing
    styling.c           XEP-0393 parser: blocks, spans, escaping
    srvmerge.c          XEP-0368 merge of direct TLS and STARTTLS SRV answers
    csi.c               XEP-0352 what to send when (fresh vs resumed session)
    scram.c             SCRAM-SHA-1/-SHA-256 client messages and checks
    certbind.c          tls-server-end-point binding from the certificate DER
pidgin-plugin/          NEW  optional Pidgin (GTK 2) plugin pidgin-xmpp2-ticks (7.9)
  tickmap.c             pure logic: tick states, glyphs, bounded LRU id map
  tickbuf.c             GtkTextBuffer only: marks, glyph insert, delete-range
  ticks.c               Pidgin glue: signals, correlation, prefs
  ticks_test.c          test hooks for integration-ticks (XMPP2_TEST_HOOKS only)
tests/
  unit/                 NEW  GTest per core/ file, run by ctest
  integration/          harness*.c, peer.py, test_*.sh
  server/               EXISTING Prosody 13 in podman
docs/                   this file, PLAN.md, GAJIM-COMPARISON.md
```

Layering rules (enforced in review, cheap to grep):

- `core/` includes only `<glib.h>`, `xmlnode.h`, `util.h` (for
  `purple_str_to_time`), never `connection.h`, `conversation.h`, `jabber.h`.
- `ext/` may include upstream headers. Upstream files include only
  `ext/ext.h` (and `msgctx.h` in `message.c`), never individual feature
  modules.
- New symbols use the `x2_` prefix. The inherited debug category `jabber`
  is renamed to `xmpp2` mechanically in M1; new modules use `xmpp2-<module>`.
  Tests assert only on `xmpp2*` categories.
- Each feature module stays well under 500 lines; split before it grows.
- Nothing under `src/` includes GTK or Pidgin headers; only
  `pidgin-plugin/` does, so the protocol package never depends on GTK.

## 5. Hook layer (`ext/ext.h`)

The only coupling between upstream core and new features. Added once in M1;
after that, feature milestones touch only their own files plus one line in
the registry table.

```c
typedef enum { X2_PASS, X2_CONSUMED, X2_DEFERRED } X2Verdict;

typedef struct {
    const char *name;
    void (*plugin_init)(PurplePlugin *p);      /* features, cmds, signals */
    void (*plugin_uninit)(PurplePlugin *p);
    void (*account_options)(GList **opts);     /* append PurpleAccountOption */
    void (*stream_new)(JabberStream *js);
    void (*stream_free)(JabberStream *js);
    /* disco#info of a trusted source: our domain, our server's disco#items,
     * our own bare JID (compare from with js->user) */
    void (*server_info)(JabberStream *js, const char *from, xmlnode *query);
    void (*pre_presence)(JabberStream *js);    /* roster done, before initial presence */
    void (*session_ready)(JabberStream *js);   /* PURPLE_CONNECTED */
    X2Verdict (*inbound)(JabberStream *js, X2Msg *m);
    void (*outbound)(JabberStream *js, xmlnode *message, X2Out *o);
    /* libpurple HTML for the body text at delivery (message.c), or NULL */
    char *(*body_html)(JabberStream *js, xmlnode *msg, const char *text);
    gboolean (*chat_joining)(JabberStream *js, JabberChat *chat); /* TRUE: hold the join */
    void (*chat_join_presence)(JabberStream *js, JabberChat *chat, xmlnode *muc_x);
    void (*chat_joined)(JabberStream *js, JabberChat *chat);  /* once per join */
    void (*stream_closing)(JabberStream *js);  /* top of jabber_close() */
    void (*carbons_settled)(JabberStream *js); /* carbons enable answered */
    void (*buddy_menu)(JabberStream *js, PurpleBuddy *buddy, GList **menu);
    gboolean (*connect)(JabberStream *js);     /* TRUE: module connects (7.21) */
    void (*stream_features)(JabberStream *js, xmlnode *features); /* each one */
    void (*presence_update)(JabberStream *js); /* status or idle may have changed */
} X2Ext;
```

`buddy_menu` (spam reporting) is dispatched by `x2_ext_buddy_menu()` from the
end of `jabber_buddy_menu()` in `buddy.c`, the one upstream line of that
feature: modules append `PurpleMenuAction` items to the context menu of a
roster buddy.

`stream_closing` (M3) runs first thing in `jabber_close()`, while buddies,
chats and the connection still exist: the last moment a module can deliver
queued messages or save state. `stream_free` runs after most of
`JabberStream` is gone. `carbons_settled` is dispatched by
`x2_ext_carbons_settled()`, which the carbons module calls once per stream
after its enable IQ was answered (result or error), or at once without
server carbons; the MAM module waits for it when the server offers carbons
and a module named `carbons` is registered (`x2_ext_registered()`), else it
queries at `session_ready`. If it never comes, the MAM watchdog sends the
query anyway after 30 s.

`body_html` is asked by `message.c` where it turns a `<body/>` into
`jm->body`, after the inbound chain has run (so after corrections rewrote the
text): the first module that returns a string wins, otherwise the text is
escaped as before. The module owns the escaping of the text it is given.

`connect` runs in `jabber_stream_connect()` when no connect server is
configured and old-style SSL is off, so also for every XEP-0198 resumption
attempt. The first module returning TRUE resolves and connects itself and
hands the socket or TLS connection to `jabber_login_callback()` /
`jabber_login_callback_ssl()` (no longer static); pending work lives in
`js->srv_query_data`, `js->connect_data` or `js->gsc`, which the inherited
close paths already cancel.

`stream_features` runs at the top of `jabber_stream_features_parse()` for
every `<stream:features/>`, before the inherited code (and the XEP-0198
resumption branch) acts on it. `presence_update` runs in
`jabber_presence_send()` after the presence went out (or was unchanged),
which covers status changes, idle changes (`jabber_idle_set()`), the
initial presence and the presence re-sent after a resumption; it never
runs before the roster (the function returns early). Both serve XEP-0352
(7.23).

Call sites in upstream code (M1): `jabber_stream_new/free`, the disco chain
in `disco.c` (server info, then a new own bare-JID `disco#info`, then roster),
`jabber.c` just before `jabber_presence_send(js, TRUE)` and after
`purple_connection_set_state(..., PURPLE_CONNECTED)`, top of
`jabber_message_parse`, `jabber_message_send`, and the self-presence branch
in `chat.c`. `JabberStream` gains one field: `X2Stream *x2`.

`server_info` only ever sees disco#info results of entities we trust: our
server domain, JIDs listed in our own server's `disco#items` (recorded per
stream by `x2_ext_server_item_add()` in `jabber_disco_server_items_result_cb`),
and our own bare JID. Results for contacts' caps, user service browsing and
remote MUC services never reach it, so a foreign domain advertising upload
or carbons is never used. It may run more than once for the same JID; hooks
must be idempotent. `x2_ext_server_info()` itself marks the own bare JID as
a trusted archive when it advertises `urn:xmpp:sid:0` or `urn:xmpp:mam:2`
(7.3).

Per-stream module state: `X2Stream` has only shared fields (dedup set,
server items, trusted archives) and `gpointer priv[X2_EXT_MAX]`, one slot
per registry position. A module calls `x2_ext_get_priv(js, &x2_ext_<me>)` /
`x2_ext_set_priv()`, allocates in `stream_new` and frees and clears in
`stream_free` (a slot left set is reported as a leak). Adding a module
therefore touches only its own files plus the registry table and the
CMake source list.

Login sequence after M1: bind, SM enable, session, server `disco#items`
and `disco#info`, own bare-JID `disco#info` (MAM support lives there on
Prosody), roster, `pre_presence` (MAM starts buffering), initial presence
(offline messages start flowing), `session_ready` (carbons enable, upload
discovery), carbons enable IQ result (or error, or no carbons support), then
the MAM catch-up query. One extra round trip at login, in exchange for knowing MAM
support before offline messages arrive.

## 6. Inbound message pipeline

Every `<message>` goes through one path. The context object:

```c
typedef struct {
    xmlnode   *outer;        /* stanza as received (borrowed from the parser) */
    xmlnode   *msg;          /* the message to show (inner for carbons/MAM) */
    gboolean   owns_outer;   /* TRUE for x2_msg_dup() copies */
    int        stage;        /* registry index of the module that saw it last */
    X2Source   src;          /* LIVE, CARBON, MAM */
    X2Dir      dir;          /* IN, OUT (sent by us from any device) */
    time_t     ts;           /* <forwarded><delay>, else inner delay, else now */
    gboolean   delayed;
    char      *archive;      /* own bare JID, or room JID for groupchat (also LIVE) */
    char      *stanza_id;    /* trusted only: by == archive and archive supports sid/mam */
    char      *key;          /* dedup key, see 7.3 */
    char      *peer;         /* conversation key: bare JID, or full for MUC PM */
} X2Msg;
```

`peer` is the full JID for a private message from a room occupant: the room
is joined, or the message carries `<x xmlns='http://jabber.org/protocol/muc#user'/>`
(XEP-0045 PMs, e.g. fetched from MAM before the join). `ts`: carbons and MAM
put the send time on `<forwarded><delay/>`, which wins over a delay on the
inner message. `message.c` takes `sent`/`delayed` from the context only.

Ownership and `X2_DEFERRED`: the context built for a received stanza borrows
it from the parser and is freed when the pipeline returns, whatever the
verdict. A module that keeps a message takes `x2_msg_dup(m)` (deep copy of
`outer` with `xmlnode_copy()`, `msg` relocated into the copy, owns both) and
returns `X2_DEFERRED`. Later it hands the copy to `x2_msg_redeliver(js, d)`,
which runs the inbound hooks after the deferring module (`stage`), delivers
if they all pass, and frees the copy in every case (a later module may
defer it again by taking its own dup).

Order of the inbound chain (registry order matters and is fixed):

1. `carbons`: if the outer stanza carries `urn:xmpp:carbons:2`
   `received`/`sent`, verify outer `from` equals our bare JID exactly, and
   for `sent` the inner `from` bare JID equals ours, for `received` the inner
   `to` bare JID equals ours (else drop and log: forged carbon). Unwrap, set
   `src=CARBON`, `dir`.
   Then `receipts-answer` (second table entry of `ext/receipts.c`): answer a
   receipt request of a live message (rule in 7.4) before `mam` can queue
   it, or drop it as the duplicate of an archive result shown during the
   catch-up (it would never be answered after that).
2. `mam`: if it carries `urn:xmpp:mam:2` `<result>`, verify outer `from` is
   the archive we queried (own bare JID or the room) and `queryid` matches
   an active query (else drop). Unwrap `<forwarded>` and check the inner
   message against the archive: account archive requires inner `from` or
   `to` bare JID to equal ours; room archive requires inner `from` bare JID
   to equal the room JID and always takes the MUC delivery path, whatever the
   inner `type` says (else drop and log: forged MAM result). Take `ts` from
   the `<forwarded><delay>`, `stanza_id` from `result@id`, `src=MAM`, `dir`
   from comparing inner `from` with our bare JID (or our nick/occupant-id in
   MUC).
3. `mam` (dedup and ordering): drop if `key` already seen. If the archive is
   in `SYNCING` and `src` is LIVE or CARBON, queue an `x2_msg_dup()` and
   return `X2_DEFERRED` (ownership: see above). Bodyless messages pass at once
   unless `x2_msg_keeps_order()` (`core/msg_order.c`, 7.13) says they refer to
   queued history. The
   queue is flushed to the UI (with dedup) on `LIVE`, on watchdog expiry and
   on stream teardown: a duplicate beats a lost message.
   An archive result whose key (stanza-id or origin-id) matches an undelayed
   message in the queue is dropped: a message archived after the catch-up
   began but before the server ran the query comes both ways, and the live
   copy is shown as it came, never flagged delayed.
4. `msgref`, `correction`, `upload`, `receipts`, `markers`, `spam`, `inlineimg`
   (table order; the full table is carbons, receipts-answer, mam, msgref,
   correct, upload, receipts, markers, migrate, spam, selfping, bookmarks,
   directtls, csi, styling, inlineimg, and modules without an inbound hook
   only need their slot):
   `msgref` consumes messages that only refer to another message (7.13) and
   rewrites replies; it must stay before `correction`, whose
   "corrected: " prefix would shift fallback ranges (7.15). Then rewrite
   corrections, consume pure control messages (`<received/>`,
   `<displayed/>` without body). `spam` (7.18) only records the last message
   per sender for a later report and never changes or consumes a message.
   `inlineimg` (last in the table, 7.19) never changes or consumes the
   message either; it only starts a background fetch for a message that all
   modules before it let through, so the text is delivered as before.
5. Deliver: `msgctx` calls the upstream handlers in `message.c` with the
   context. Where `message.c` turns the `<body/>` into HTML it asks the
   `body_html` hook (5): XEP-0393 styling (7.20) renders the text as it is
   after the chain above, so a correction's "corrected: " prefix is already in
   it. `dir=OUT` writes into the IM conversation for `peer` with
   `PURPLE_MESSAGE_SEND | PURPLE_MESSAGE_REMOTE_SEND`; `dir=IN` keeps the
   existing `serv_got_im`/`serv_got_chat_in` path with `ts` and
   `PURPLE_MESSAGE_DELAYED` when `delayed`. Chat states are ignored unless
   `src=LIVE && dir=IN && !delayed`.
6. After delivery, `mam` records the key and, if the archive is `LIVE`,
   advances the cursor.

Outbound (`jabber_message_send` -> `outbound` hooks): add `<origin-id>`
(XEP-0359, a fresh UUID, also used as the stanza `id`), `<request/>`
(receipts, chat/normal only), `<markable/>` (1:1 only), and record the key
in the ring so a later MAM catch-up does not show our own message twice.

## 7. Feature data flows

### 7.1 Carbons (XEP-0280)

`server_info`: note `urn:xmpp:carbons:2`, only from our server domain or our
own bare JID (never from a component). `session_ready`: send
`<enable/>`. The account-archive MAM query is sent only after the enable IQ
result (or error) arrives, signalled by `x2_ext_carbons_settled()` (called at
once when the server has no carbons); querying earlier opens a window in which a message
from another device is neither in the catch-up nor copied to us. Inbound handled in step 1 above. Sent carbons appear as outgoing
lines in the right conversation; received carbons appear as normal incoming.
Validation lives in `core/carbon_parse.c`: outer `from` absent or exactly our
bare JID, one `<sent/>` or `<received/>`, inner type chat or normal, the
own-side inner JID is ours (`from` for sent, `to` for received). Failures are
dropped with the `xmpp2-carbons` line "forged carbon dropped". No carbons
`<private/>` or `<no-copy/>` is added to our sends.
No receipts or markers are sent in response to a carbon (the receiving
device does that).

### 7.2 MAM (XEP-0313) and catch-up

Per archive (the account archive, one per joined MAM room) a small state
machine lives in `ext/mam.c`:

```
IDLE --start--> SYNCING --fin complete--> LIVE
                  |  ^ fin incomplete: next page (after=<last>)
                  |  item-not-found on after=cursor: retry with start=cursor_ts
                  +--error--> LIVE (flush queue, log, notify once)
                  +--watchdog: 30 s without a result or fin--> LIVE
                       (flush queue, one system notice "history incomplete")
```

Stream teardown in any state flushes the queue to the UI before the
`JabberStream` is freed (`stream_closing` hook). Implementation (M3):
`ext/mam.c` (hooks, result checks, dedup), `ext/mam_sync.c` (this state
machine), `ext/statefile.c` (9), `core/mam_proto.c`, `core/store.c`. Debug
category `xmpp2-mam`. Test hook (compiled in only with
`cmake -DXMPP2_TEST_HOOKS=ON`, as in CI; release builds ignore the
variable): with `XMPP2_TEST_MAM_STALL` set in the environment the query is
built and logged but never sent, so the watchdog and teardown paths can be
tested. ctest passes `XMPP2_TEST_HOOKS=1|0` to every test; the
stall parts exit 77 (skipped) without it.

Queries (`core/mam_proto.c`): `urn:xmpp:mam:2` form with optional `start`
and `with`, RSM `<max>` 100 and `<after>`/`<before/>`. Page responses are
`<result>` messages followed by the IQ `<fin complete=... ><set><first/>
<last/></set></fin>`. Results arrive before `<fin>` on the same stream, so
when `<fin>` is processed every result of that page is already delivered.

Account archive, after the carbons enable result (follows Gajim's `mam.py`):

- Cursor stored: `after=<cursor>`, page until `complete='true'`, at most
  `mam_max_pages` (20, i.e. 2000 messages). Beyond the cap: stop, jump to the
  last page (`<before/>`, `max=100`) and write one system notice "older
  history skipped" into each affected conversation.
- No cursor, fresh account: `start = now - mam_initial_days` (account
  option, default 1; Gajim uses 7 but Pidgin opens a window per
  conversation). 0 means cursor-only.
- No cursor, cloned account (`[meta] initial=cursor-only`): fetch only the
  latest id (`<before/>`, `max=1`) to set the cursor, display nothing, so
  history prpl-jabber already logged is not replayed.
- `item-not-found` (cursor pruned from the archive): retry once with
  `start=cursor_ts`, skipping any result whose id equals the old cursor
  (the `start` bound is inclusive), else apply the first-run rule.
- Empty first page after a cursor: Prosody's internal storage answers an
  unknown `after` id with an empty, complete page instead of
  `item-not-found`. When the account advertises `urn:xmpp:mam:2#extended`,
  an empty first page triggers a probe (`ids=<cursor>`, `max=1`, results not
  shown); cursor not found means the same retry as `item-not-found`. Known
  limit: when the cursor id is corrupt rather than pruned, the message at
  `cursor_ts` itself can show once more (its real id differs from the stored
  one).
- Offline storage (XEP-0160) overlap: an offline copy that the archive also
  returned is caught by its stanza-id (`S:` key) at flush time. Only after
  a complete catch-up that ended on the newest page because of the page cap
  are queued messages that are delayed and carry a trusted stanza-id
  dropped without being seen: they lie in the part the cap skipped on
  purpose, and showing them after the newest page would break ordering
  (`x2_mam_queued_fate()`). In every other case they are shown: dropping
  them could only lose messages.
- Incomplete catch-up (error, watchdog, teardown): the cursor is frozen for
  the rest of the session, live messages no longer move it, so the next
  login fetches the gap again. Every message shown while the cursor is
  frozen also has its key put in the persisted ring, so the refetched gap
  shows nothing twice. After an error, the watchdog or a full queue there
  is always one notice: account-level (`purple_notify_message()`) for the
  account archive, plus a line in each conversation that had queued
  messages; one line in the room for a room archive.

Rooms (M4), on join: disco#info the room before sending the join presence
(cached per stream; Gajim does the same). If the room advertises
`urn:xmpp:mam:2`, join with `<history maxchars='0' maxstanzas='0'/>` (some
servers honour only one of the two). `chat_joined` fires once per join, on
the first self-presence carrying status code 110, never on a nick change or
a later self-presence update; it then queries the room archive (`to=room`):

- Cursor stored and newer than `mam_muc_threshold_days` (default 2):
  `after=<cursor>`, paged, at most 10 pages; beyond that jump to the last
  page and write one system line "older history skipped".
- Otherwise: last page only (`<before/>`, `max=50`), plus the same system
  line when the `<fin/>` says the page is not the whole archive
  (`complete='false'`). This mirrors classic MUC history but without
  replaying it on every rejoin. If a stale cursor is still inside that page,
  the messages up to it were shown before: they are dropped and there is no
  notice.
- Room without MAM: unchanged upstream behaviour (legacy history).

Implementation (M4): `ext/mam_muc.c`. `jabber_join_chat()` asks the
`chat_joining` hook, which sends the room `disco#info` and holds the join
(at most 5 s; on timeout the join goes ahead as a room without MAM); the
answer is cached per stream (errors are not, a room created by the join is
asked again next time), marks the room trusted for stanza-ids
(`x2_ext_archive_trust()`) when it advertises `urn:xmpp:mam:2` or
`urn:xmpp:sid:0`, and releases the join through `jabber_chat_send_join()`,
whose `chat_join_presence` hook replaces any user `<history/>` with
`maxchars='0' maxstanzas='0'` for a MAM room. `presence.c` resets
`chat->joined` on an unavailable self-presence only when it is not a nick
change (status 303), so `chat_joined` fires once per join. Each room has its
own `X2MamArchive` (the same state machine as the account archive in
`ext/mam_sync.c`: queue, watchdog, item-not-found retry, probe, frozen
cursor), page size 50, cap 10 pages, cursor in the state file section
`[archive <room>]`. Room results are accepted only from the room's bare JID
with the room's active queryid and an inner `from` of the room, are always
delivered as groupchat into the room (`x2_mam_room_result_check()` forces
the inner `type`), and are never treated as 1:1. Results of a last-page
query are held until its `<fin/>` decides the notice, and are capped at the
`max` asked for (`x2_mam_page_limit()`): results beyond it are dropped as
forged, with a debug line, and do not restart the watchdog. Live groupchat of a
MAM room is deduplicated (`S:` key of the room's stanza-id) and queued while
the room syncs; rooms without MAM are not touched. Our own messages sent
from another device come back from our nick and are marked sent by
libpurple. MUC private messages are 1:1 messages of the account archive:
the `muc#user` hint keeps the occupant full JID as the conversation.

Ordering: Pidgin can only append to a conversation. While an archive is
`SYNCING`, live and carbon messages for it are queued and flushed in arrival
order after the last page, dedup applied at flush time. This also absorbs
the XEP-0160 offline flood that Prosody delivers right after initial
presence, because the account archive enters `SYNCING` in `pre_presence`.
Messages without a `<body/>` (chat states, receipts, markers, a room
subject) are not queued: they pass at once. The queue holds at most 5000
messages per archive; one more ends the catch-up as incomplete (frozen
cursor, "history incomplete" notice) and delivers the queue.

Cursor updates: after every `<fin>` (cursor = `last`, timestamp = last
delivered `ts`), and for live messages only once the archive is `LIVE`
(Gajim's `is_catch_up_finished` rule). Never from a message that lacks a
trusted `stanza-id`.

Delivery guarantee: at least once across a crash, bounded by the 2 s write
debounce (see 9); exactly once otherwise.

### 7.3 Dedup keys

- `S:<archive bare JID>:<stanza-id>` when the message has a trusted
  stanza-id (stanza-ids are unique within one archive only, so two archives
  that issue the same id do not collide; XEP-0359:
  `by` equals the archive JID and the archive advertised `urn:xmpp:sid:0` or
  `urn:xmpp:mam:2`; otherwise stanza-ids are spoofable and ignored). Every
  message has an archive, live ones included: our own bare JID, or the room
  bare JID for `type='groupchat'`. Trust is a per-stream flag per archive:
  the own bare JID gets it from the account `disco#info`
  (`x2_ext_server_info()`), a room from its `disco#info` before the join
  (M4, `x2_ext_archive_trust()`). Without it a remote sender could forge
  `<stanza-id by='me'/>`; a server that advertises sid strips such forgeries.
- Otherwise `O:<dir>:<peer>:<origin-id>`. Every message we send carries an
  origin-id (6), so this covers our own sends.
- Otherwise no key: the message is never treated as a duplicate. The stanza
  `@id` is never used: it cannot tell our ids from foreign ones.
- Inner keys (`O:`) are recorded only for messages delivered without a
  trusted stanza-id, and a MAM result consults them in addition to its
  `S:` key. This recognises in a later catch-up a message first seen live
  without a stanza-id (our own sends; Prosody does not stamp sent carbons),
  without letting an attacker-chosen origin-id suppress an archived message.

Two stores: an in-memory LRU of 4096 keys per stream (`core/dedup.c`), and a
persisted ring of the last 256 non-`S:` keys per archive in the state file,
which covers exactly the messages the cursor cannot (own sends and sent
carbons after the last received stanza-id). Ring entries are opaque strings:
one written by an older version (`S:<id>` without the archive) never matches
a new key and ages out of the ring.

### 7.4 Delivery receipts (XEP-0184)

Implemented in `ext/receipts.c` (`core/receipt_parse.c`). Outgoing:
`<request/>` on 1:1 messages with a body, unless the recipient resource is
known from caps and lacks `urn:xmpp:receipts`, or is a room occupant
(unknown caps count as supported); the (bare JID, id) pair is remembered in a
256 entry set. Incoming request (answered by the `receipts-answer` entry,
which runs before `mam`, so a live message queued or deduplicated during
the MAM catch-up is still answered, on arrival): reply
`<received id=.../>` to the full JID only when `src=LIVE` and `dir=IN`
(a stanza from the server's offline store, `delayed`, is still LIVE: its
sender is waiting for the receipt, so it gets it at login; MAM results and
carbons never do), `type!='groupchat'` and the sender is in the roster with
presence subscription (no presence leak to strangers; same as Gajim; the
check is `x2_peer_sees_us()`, shared with markers). Incoming `<received/>`: emit the purple
signal `xmpp2-receipt` (account, bare peer, id), only for a (peer, id) we
asked for and only when `x2_msg_is_live_incoming()`. Pure receipts are
consumed whatever their source. Pidgin 2 cannot decorate an
already written line, so v1 has no visual ticks; an account option
"Show delivery and read notices" (default off) writes a short
`PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG` line. The optional Pidgin
plugin `pidgin-xmpp2-ticks` renders ticks from the signals (7.9). For it,
`receipts_outbound` also emits `xmpp2-sent-message` (account, peer, id,
plain body) for every outgoing 1:1 message with a body and an id, whatever
the caps say, before the request decision; it fires while libpurple sends,
before the UI writes the sent line. The peer is the conversation's name as
`x2_msg_peer_of()` gives it: the bare JID, or `room/nick` for a private
message to a room occupant, so a UI finds the right conversation. No
`<request/>` goes to a room occupant, so no receipt or marker comes back for
such a message and it never gets a tick.

### 7.5 Chat markers (XEP-0333)

Implemented in `ext/markers.c`. Outgoing messages get `<markable/>` under the
same caps rule as receipts. Incoming markable messages (live and MAM, not
carbons: the other device marks those) record the newest per contact (by
`ts`); a `displayed` is sent to the bare JID at most once per remembered id,
and only to contacts with presence subscription FROM (`x2_peer_sees_us()`,
the receipts gate): only those are recorded, in a table capped at 256
contacts that drops the least recently updated one.
Sending `displayed`: connect to
`conversation-updated` with `PURPLE_CONV_UPDATE_UNSEEN`; Pidgin sets the
conversation data `unseen-count` to 0 when the user focuses the window
(`pidgin/gtkconv.c` 7860, 8491). At that moment send one `<displayed id>` for
the newest markable incoming message of that 1:1 conversation (including
ones fetched by MAM). 1:1 only in v1. Incoming markers: signal `xmpp2-marker`
(account, bare peer, id, marker name) plus the same optional notice, under
the same "asked for" rule as receipts. Known limit: a message read in an
already focused window never resets the unseen count, so it is not marked
until the next reset. Read-state sync from our other devices
(sent `displayed` carbons, XEP-0490) is later.

### 7.6 Message correction (XEP-0308) (implemented)

Module `correction` (`ext/correct.c`), after `mam` in the inbound chain, so
live, carbon and MAM messages are treated alike and only once. Every message
with a body is recorded in a bounded log (2048 ids per stream, oldest
dropped first) as (conversation `peer`, id) -> author, for `id`,
`origin-id` and the trusted `stanza-id`. The first author of an id stands.
The author is the bare JID in 1:1 and, in a room, the XEP-0421 occupant-id
when present and the room advertises `urn:xmpp:occupant-id:0` in its
`disco#info` (cached by `mam_muc.c`, `x2_mam_room_has_occupant_id()`: a room
that does not advertise it does not strip forged ids), else the full JID
(room/nick). The rule lives in `x2_correct_sender()`, shared with the
message references (7.16).

Incoming `<replace id=X>` with a body is accepted only if X was recorded in
the same conversation from the same author. An accepted correction is
shown as a new line whose text is prefixed with `corrected: ` (the body is
rewritten in the stanza before delivery, the XHTML-IM alternative is
dropped so it cannot hide the marker), and logged like any message, since
libpurple cannot edit history. A correction of an unknown id (not seen in
this session or in the MAM data fetched so far) or by another author is
shown as a plain message without the marker, with a warning in the
`xmpp2-correct` debug category. Corrections themselves are never recorded as
originals, so a later correction still names the first message.

Outgoing: the `correction` outbound hook remembers the id of the last
message we sent per conversation (1:1 and rooms; also taken from sent
carbons of our other devices). `/correct TEXT` (`ext/correct_cmd.c`,
registered for IM and chat) sets that id as `pending`, sends TEXT through
the normal send path (shown and logged as a sent line) and the hook adds
`<replace id=last/>`. A correction is not itself remembered as the last
message, so repeated `/correct` always names the original. Without an
earlier message the command fails with a message. Advertises
`urn:xmpp:message-correct:0`.

### 7.7 HTTP File Upload (XEP-0363)

Implemented in `core/upload_proto.c` and `core/upload_http.c` (pure logic,
unit tested), `ext/upload.c` (discovery, prpl entry points),
`ext/upload_xfer.c` (the `PurpleXfer`, slot request, result handling) and
`ext/upload_put.c` (the streaming HTTP PUT client).

Discovery: in `server_info`, a JID that is our server domain or an item of
our own server's `disco#items` (never our own bare JID, foreign upload
services are never offered) advertising `urn:xmpp:http:upload:0`, with
`max-file-size` from its x-data. The first service wins.

`send_file`, `new_xfer` and `chat_send_file` (rooms) create a `PurpleXfer`
(type SEND) with our own ops when a service exists, else they fall back to
the inherited SI transfer (`can_receive_file` is TRUE whenever a service
exists: the URL reaches anybody). On init the size is checked against
`max-file-size`, before any network request, and an empty file is refused.
There is no limit of our own: the file is streamed, so the server's
`max-file-size` (none announced = none) is the only cap. Then:

1. IQ get `<request filename size content-type/>` to the service (content
   type from a small extension table, else `application/octet-stream`). The
   answer must come from the discovered service.
2. `<slot>`: `<put url>` with optional headers and `<get url>`. Only
   `Authorization`, `Cookie` and `Expires` are used (other names are
   dropped, counted and logged as a number only). A kept header value with
   CR, LF or any other control character fails the whole slot (header
   injection). Header values are trimmed. Both URLs must be http(s), carry
   no user info, no IPv6 literal, no spaces or control characters, and must
   be https unless the account option `allow_plain_http_upload` ("Allow
   unencrypted file upload", default off) is set.
3. `PUT`, streamed from disk by `ext/upload_put.c`, a minimal HTTP/1.1
   client of our own (libpurple's fetch API can only send a request that is
   one buffer in memory). The head is built by `x2_upload_put_head()`
   (`Host`, `User-Agent`, `Content-Type`, `Content-Length`, the allowed slot
   headers, `Connection: close`; no `Expect`, no chunked encoding). The
   connection is `purple_proxy_connect()` for `http` (so the account proxy
   applies) or `purple_ssl_connect()` for `https`: libpurple's SSL plugin and
   its certificate verification (the `x509_tls_cached` verifier, the same as
   for the XMPP stream), with the URL host as server name (SNI) and
   verification name, port from the URL (default 443/80). One watcher
   (`purple_input_add()` on the socket, `READ | WRITE` while writing, `READ`
   afterwards) drives everything. Per main loop turn at most 256 KiB are
   written: first the head, then chunks of 64 KiB read from the file with
   `fread()` into one buffer. A write that returns EAGAIN keeps the buffer and
   offers the same bytes again on the next turn (GnuTLS requires that), so a
   slow server slows the read and memory stays one chunk (plus the stdio
   buffer) whatever the file size. `READ` is watched during the write so an
   early answer (413, 401) is seen at once; when the socket refuses our data
   (EPIPE, reset) the response is still read before the failure is reported.
   The status line is read by `x2_upload_resp_feed()` (interim 1xx
   responses are skipped, the rest of the response is ignored). 200, 201 and
   204 are success (`x2_upload_put_status_ok()`: XEP-0363 says 201, some
   servers differ). A 3xx is never followed (it could lead to plain http or
   to another host, with our slot headers) and fails with its own "redirected"
   message; 401 and 403, 413 and any other status have their own messages. A
   file that shrinks while it is read fails the upload ("the file changed").
   The logic that can be tested without sockets is in `core/upload_http.c`:
   the accounting of head, body and sent bytes (`X2UploadSend`), the progress
   steps and the response parser. EAGAIN and EINTR both mean "wait for the next
   event" (`x2_upload_io_retry()`). An inactivity watchdog
   (`purple_timeout_add_seconds()`, 60 s, `X2_UPLOAD_STALL_SECS`) is armed
   when the PUT starts, re-armed after every byte sent or received and
   removed with the PUT; when it fires the upload fails with "the upload
   stalled" (a server that stops reading or never answers). Test hook
   (`-DXMPP2_TEST_HOOKS=ON`): `XMPP2_TEST_UPLOAD_STALL_SECS` shortens it
   (`test_upload_errors.sh`, stall mode of `upload_stub.py`). Not done:
   `Expect: 100-continue`.
4. Send `<message type='chat|groupchat'>` with the GET URL as body plus
   `<x xmlns='jabber:x:oob'><url/></x>` through the normal outbound path
   (`x2_msg_prepare_outgoing`: origin-id, hooks), echo it locally for 1:1
   (a room reflects it), complete the xfer.

Progress: when the connection is up the `PurpleXfer` is started with
`purple_xfer_start(xfer, -1, NULL, 0)` (no descriptor for libpurple: it only
sets status and start time, which the transfer window uses for its rate and
"waiting" text), then `purple_xfer_set_bytes_sent()` and
`purple_xfer_update_progress()` after every percent of the file (at least
every 64 KiB, and at the end), counting bytes accepted by the socket. The
transfer window's Cancel button runs `purple_xfer_cancel_local()`, which frees
the upload (`cancel_send`): watcher removed, socket (or SSL connection)
closed, file closed; a callback from inside the PUT's own progress call is
safe (the PUT is freed when the callback returns).

Errors reach the user through `purple_xfer_error()` ("File upload of X
failed: reason") and cancel the transfer; the same text is logged under
`xmpp2-upload`. Logging: never the slot URLs (signed tokens) or headers; the
only URL data in our log is the PUT host and scheme. Our own client logs no
URL at all (libpurple's fetch code logged the request head and, with an
unbounded response, the full URL; it is no longer used). The XML console of
the stream still shows the slot IQ, as for any stanza.

Memory: one 64 KiB buffer, the request head and the 16 KiB response window,
independent of the file size (the integration tests upload 50 MiB with a peak
RSS growth below 16 MiB, in practice a few hundred kB). The file is read with
a blocking `fread()` of one 64 KiB chunk per write, on the main loop, so a
slow disk or a file on a stalled network file system stalls the UI for that
read (the watchdog above cannot help: it runs on the same loop). Reading in
a thread would remove this; not done for v0.2.0 (listed in the README
limitations). In-flight uploads live in the
module's per-stream state (not in `js->file_transfers`, whose entries the SI
code casts to its own struct) and are cancelled in the `stream_closing`
hook, while `js->iq_callbacks` still exists (a slot IQ callback is removed
on cancel); `stream_free` only checks that none is left.
Receiving needs nothing new: `jm_body_with_oob()` already shows the URL.

### 7.8 Stream management (XEP-0198), audit result

Upstream `stream_management.c` implements counting and acks only. Findings
(upstream):

1. No resumption: sends `<enable/>` without `resume='true'`, ignores
   `<enabled id max>`, never sends `<resume>`.
2. Unacked queue is keyed by bare JID and survives the `JabberStream`; on the
   next login `jabber_sm_enable()` blindly resends everything (stale IQs,
   presence, and messages the server may already have) on a new session.
3. `<r/>` is sent after every outbound stanza (doubles traffic).
4. `h` handling ignores 32-bit wrap and never validates `h` against
   `sm_outbound_count`.
5. `<failed/>` drops the queue silently, losing unacked messages without
   telling the user; the XEP-0198 1.6 `h` attribute on `<failed>` is ignored.

M9 (done) fixes 2 to 5 (M10 fixes 1, below), contained in
`stream_management.c` plus the pure `core/smstate.c`:

- State (counters, unacked queue, `<enabled id max resume location>`) lives
  in a table keyed by `PurpleAccount`, not in `JabberStream`, so M10 can
  keep it across a transport reconnect. `jabber_close()` frees it via
  `jabber_sm_close()`; `JabberStream` keeps only `sm_state` (and, since
  M10, `sm_resume` while a resumption runs).
- `<enable/>` was sent without `resume='true'` in v0.1.0 (tech lead
  decision: the server must not hold a session we never resume); since M10
  it carries `resume='true'` unless the account option `sm_resume` is off.
  `<enabled id max resume location>` is parsed and logged (debug
  `xmpp2-sm`).
- In v0.1.0 only `<message>` stanzas with a body and a `to` were copied
  into the unacked queue; since M10 every stanza is copied (a resumption
  resends all of them). Only messages with a body are ever reported.
- Raw XML from `send_raw` (the XML console) is parsed while SM is on (a
  wrapper element allows several top-level stanzas in one write) and each
  stanza is counted like any other, else the server's `h` overtakes ours and
  the stream ends with `handled-count-too-high`. Input that is not a
  sequence of complete elements is refused (not sent) with an error
  dialog while SM is on.
- Counters wrap modulo 2^32. Each queued stanza carries its sequence number,
  so an ack trims exactly the stanzas in `(acked, h]` even after the queue
  overflowed. An `h` beyond what was sent ends the stream with
  `handled-count-too-high` and a connection error.
- The queue is bounded at 1000 stanzas (`SM_MAX_QUEUE`), counting every
  stanza kind (IQs and presence as well as messages); overflow evicts the
  oldest and is counted ("untracked" in the debug log). That is the memory
  bound: 1000 copied `xmlnode` trees per account, whatever their size, until
  the server acks them (about every 5 stanzas or 2 s).
- `<r/>` goes out after 5 unrequested stanzas or 2 s after the last stanza
  (idle timer), only once `<enabled/>` arrived; a server `<r/>` is answered
  at once. A 20 message burst costs 4 `<r/>` instead of 20.
- `<failed h='N'/>` trims exactly N (logged), then drops the rest of the
  queue: without a session those stanzas went over a plain stream.
- Every `<enable/>` starts from zero and never resends an earlier queue.
- On `connection-error` every unacked `<message>` with a body is written to
  its conversation as a system/error line "Connection lost: this message
  may not have been delivered: TEXT"; then the queue is emptied. Tech lead
  decision for v1: the user is told instead of an automatic resend; the
  MAM-checked resend once planned here is left for M10/M3 follow-up if
  wanted. A clean sign-off reports unacked messages the same way ("Signed
  off before the server confirmed this message, it may not have been
  delivered: TEXT"): the stream close does not wait for a last ack.

#### M10: resumption as a silent reconnect

Any `purple_connection_error` tears down buddies and chats, which the server
does not send again after a resume, so resumption happens inside one
`PurpleConnection` that stays `PURPLE_CONNECTED`. Files: `sm_resume.c`
(transport lifecycle), `stream_management.c` (`<resume/>` state, ids),
`core/smresume.c` (attempt policy) and `core/smstate.c`
(`x2_sm_state_resumed()`), all with debug category `xmpp2-sm`.

- Every transport failure in `jabber.c` (read or write error, server closed
  the socket, ping timeout, a failed connect or TLS handshake of an
  attempt) goes through `jabber_stream_lost()`. A deliberate close
  (`jabber_close()`: sign-off, account removal, quit) never does.
- A loss resumes only when the account is fully connected, SM is enabled
  with `resume='true'` and an id, and no error is pending. Then
  `js->sm_resume` is set; while it is set, stanzas sent by anything (UI,
  modules, XML console) are counted and queued but not written, `<r/>` and
  `<a/>` are not sent, the keepalive is off and connect progress is not
  reported (the UI keeps showing the account online).
- The teardown (`jabber_transport_close()`: socket or TLS, parser, write
  buffer, SASL state, keepalive and inactivity timers) runs from a 0 s
  timeout, never inside the parser. Roster, buddies, chats and IQ
  callbacks stay.
- Bounded: 2 attempts, the first after 1 s, the second 5 s after the first
  failed; each attempt has 20 s to reach `<resumed/>`; no attempt starts
  after the window, which is the server's `max` (60 s if absent, capped at
  600 s).
- An attempt runs the normal connect (SRV, TCP, STARTTLS, SASL). The
  post-auth `<stream:features/>` go to `jabber_sm_resume_features()`: with
  SM offered it sends `<resume previd h/>` (our inbound count) instead of a
  bind; without SM it gives up.
- `<enabled location=.../>` is parsed and logged but deliberately ignored:
  a resumption always reconnects to the configured server (the normal
  connect path, domain certificate check), never to a host the server
  names, which would let a compromised or spoofed `<enabled/>` redirect the
  stream and the credentials of the SASL exchange.
- `<resumed/>` and `<failed/>` are acted on only as the answer to a
  `<resume/>` that this stream sent (`resume_sent`) and only once SASL is
  done (`x2_sm_resume_reply_ok()`); a `<resumed/>` at any other time, in
  particular before authentication, is a protocol error and disconnects
  (`integration-sm_resume` has a rogue server for it). `h` of `<resumed/>`,
  `<a/>` and `<failed/>` is parsed strictly (`x2_sm_parse_h()`: decimal
  digits, 0..2^32-1; anything else is a protocol error, for `<failed/>` the
  `h` is ignored). The resume id is a session secret: the debug log shows
  only its first four characters (`x2_sm_id_log()`).
- `<resumed h/>`: `h` must match `previd` and must not exceed what was sent
  (modulo 2^32). The queue is trimmed to `h`, the rest (stanzas lost in
  flight, then those held during the gap) is written again in order with
  its original sequence numbers (raw, not counted again), then `<r/>`. A
  status change made during the gap is sent after that. No bind, no
  roster fetch, no initial presence, no `x2_ext_session_ready()`: MAM does
  not catch up again, carbons stay enabled on the server, rooms stay
  joined.
- `<failed/>` (debug `resume failed (condition)`), an invalid `<resumed>`,
  an unacked stanza evicted from the full queue, no attempts left or the
  window over: `h` on `<failed>` is applied, then the usual
  `purple_connection_error` (network error). The `connection-error`
  handler reports the unacked messages as in v0.1.0, the UI reconnects
  with a full login (bind, roster, rooms rejoined by Pidgin), MAM fills
  the gap.
- `jabber_close()` cancels the attempt and every timer first. A clean
  sign-off sends `</stream:stream>`, which ends the session on the server
  (Prosody does not hibernate it; `integration-sm_resume` checks that the
  room sees us leave at once). A sign-off during a resumption cannot reach
  the old session: the server drops it after `max`.
- NetworkManager: on a "network down" event Pidgin calls
  `purple_account_disconnect()` on every account (`pidgin/gtkconn.c`,
  `pidgin_connection_network_disconnected()`), and on "up" it signs them on
  again. For libpurple that is a deliberate disconnect: no resumption, the
  closing `</stream>` usually does not reach the server, so the server
  keeps the old session until `max` or until our next login replaces the
  resource; the new login is a full one with MAM catch-up. Resumption
  covers drops the socket notices first (Wi-Fi roaming, suspend without NM,
  a NAT timeout, a server-side TCP reset) and ping timeouts.
- Test hook (`-DXMPP2_TEST_HOOKS=ON`): `XMPP2_TEST_SM_RESUME_DELAY_MS`
  stretches the first delay so a test can act while the transport is down.

MAM, not SM, is the primary offline-messaging mechanism.

### 7.9 Delivery and read ticks in Pidgin (`pidgin-xmpp2-ticks`)

Optional Pidgin 2 plugin (id `gtk-xmpp2-ticks`, file
`pidgin-xmpp2-ticks.so`, sources in `pidgin-plugin/`), built when CMake finds
`pidgin.pc` (`XMPP2_PIDGIN_PLUGIN=AUTO|ON|OFF`), installed into
`pkg-config --variable=plugindir pidgin`, packaged separately. It exports
only `purple_init_plugin` (same version script as the prpl) and is not linked
with `--no-undefined`: `pidgin_*` symbols come from the executable.

Pidgin 2 cannot rewrite a written line, but its conversation view
(`GtkIMHtml`) is a `GtkTextView` that only appends, so the plugin keeps a
`GtkTextMark` at the end of each sent line and later inserts a glyph there
with `gtk_text_buffer_insert_with_tags()`.

Correlation of a message id with its line. libpurple's `common_send()`
calls `serv_send_im()` and then `purple_conv_im_write()` in one call stack,
and emits `sent-im-msg` at the end:

1. `xmpp2-sent-message` (prpl, from `receipts_outbound`) stores
   (account, peer, id) as *pending* and adds a `G_PRIORITY_HIGH` idle that
   drops it.
2. `displayed-im-msg` (Pidgin, after `pidgin_conv_write_conv()` appended the
   line) with `PURPLE_MESSAGE_SEND`, the same account and the same
   normalized peer as the conversation: create an anonymous left-gravity mark
   at the buffer end, map id -> mark, clear pending.
3. `sent-im-msg` clears pending too (send failed, or another plugin
   suppressed the display). Because pending never survives to the next main
   loop iteration, a sent line written later without a send (a carbon of our
   other device, a `serv_got_im()` echo) is never tagged with a stale id.

Assumptions of the correlation. It relies on libpurple's call order
(`serv_send_im()` before `purple_conv_im_write()` inside one `common_send()`
call stack): a libpurple that reorders them, or a UI that writes the line
elsewhere, breaks it silently (no tick, never a wrong one: the pending id
lives only until the end of that call stack). There is one pending slot, so
a plugin that sends several messages from one call stack ticks only the
last whose line is written. The same holds for OTR-style plugins that turn
one user line into several stanzas (fragments, key exchange): only the last
id gets the line, the others have none and never tick.

Updates. `xmpp2-receipt` gives delivered, `xmpp2-marker` gives delivered for
`received` and displayed for `displayed` or `acknowledged`; a state never
goes back. The conversation is found with
`purple_find_conversation_with_account()` (the prpl's normalize makes bare
and full JID names meet); the glyph (" ✓", " ✓✓", or the ASCII or
word style) replaces the previous one only if that text is still intact at
the mark, in a grey or blue tag at `PANGO_SCALE_SMALL`. Glyphs are display
only: never logged, never sent.

State and lifetime. One `X2TickBuf` per view, stored as object data on the
`GtkIMHtml` and freed from its `destroy` handler (window or tab closed,
conversation destroyed); contact-merged IMs share it. It holds at most 200
ids, least recently used dropped, deleting their marks. Lines that leave the
buffer leave the map: a `delete-range` that covers a mark
(start < mark <= end: scrollback trimming in `pidgin_conv_write_conv()`,
`gtk_imhtml_clear()` for "Clear Scrollback") forgets the id, and
`cleared-message-history` clears the map. A range that starts exactly at a
mark keeps it: that is Pidgin's typing notice, appended after the last line
between `typing-notification-start` and `-end`; when a glyph goes where
that notice starts, the start mark is moved past the glyph so removing the
notice does not take the glyph along.

Robustness. The prpl may be missing or load after the plugin: its signals
are connected when `purple_plugins_find_with_id("prpl-xmpp2")` finds it
loaded, or on `plugin-load`, starting with `xmpp2-sent-message` (a prpl
without it gets no handlers, with an error in the debug log), and are
forgotten on `plugin-unload` (libpurple drops the handlers with the
instance). Unloading the plugin disconnects every signal and frees every
`X2TickBuf`; glyphs already drawn stay. Preferences under
`/plugins/gtk/xmpp2-ticks`: `enabled` (default on) and `style`
(`checks`, `ascii`, `words`).

Known limits: 1:1 only (a MUC private message is recorded under its
`room/nick` conversation but never ticks, see 7.4); no ticks on history, MAM or carbon lines, or after
the view was rebuilt; a contact that answers without the request caps
(7.4) gets none. Tests: `unit-tickmap` and `unit-tickbuf` (a plain
`GtkTextBuffer` fed like Pidgin writes, no display), `smoke-ticks-load`, and
`integration-ticks`, where a real Pidgin under Xvfb signs in to Prosody and
a test hook (`XMPP2_TEST_HOOKS`, `XMPP2_TICKS_TEST_PEER`) sends a line and
logs the view's text after each update.

### 7.10 MUC self-ping (XEP-0410) (implemented)

A room can forget us without telling us (server restart, a session the room
timed out, a netsplit between our server and a remote room): the user then
sees a joined room that never delivers anything.  `ext/selfping.c` keeps one
timer per stream (started at `session_ready`, stopped in `stream_closing` and
`stream_free`; 30 s tick, 1 s with the test hook) and, per joined room, the
time of the last stanza from it.  Nothing outside the module changed:

- Traffic: the `jabber-receiving-xmlnode` signal sees every inbound stanza;
  one whose `from` bare JID is a tracked room (messages, presences, IQ
  answers) refreshes that room.  A room with traffic is never pinged.
- Ping: when `core/selfping.c` `x2_selfping_due()` says nothing was heard for
  the idle interval (600 s, `XMPP2_TEST_SELFPING_SECS` with the test hooks),
  an `urn:xmpp:ping` IQ goes to our own occupant JID `room@service/nick`.
  Only fully joined MUC rooms (`chat->muc`, `chat->joined > 0`, not left)
  are judged.  The IQ id is kept in a per-stream table.
- Answer: the `jabber-receiving-iq` signal, which runs before the callback
  table, hands the answer to `x2_selfping_classify()`, which needs the
  answer's `from`: the inherited IQ code refuses a reply from another entity
  than the one asked, and XEP-0410 wants exactly that case judged (a room
  or service may answer for the occupant; Prosody 13 answers
  `not-acceptable` from the occupant JID itself).  Result: joined.  Error from the occupant JID: service-unavailable
  and feature-not-implemented mean joined, not-acceptable and item-not-found
  mean lost, anything else (remote-server-not-found, remote-server-timeout,
  ...) is inconclusive.  Error from the room's bare JID or its service
  domain: lost.  Any other sender: ignored (the IQ stays unconsumed).  A ping
  without an answer in 30 s is dropped and asked again after another idle
  interval; an inconclusive answer waits just as long.
- Lost: the module resets `chat->joined`, clears the roster and sends the join
  presence again with `jabber_chat_send_join()`, so the stored components
  (nick, password) apply and the `chat_joined` hook runs once more.  The room
  archive catch-up (7.2) hangs off that hook and fills the gap.  When the
  room confirms (self-presence 110, within two minutes) one system notice
  "Rejoined room after a lost connection" is written.  If the join fails the
  inherited error path shows the error as for any failed join, and the room
  is not pinged again until the user joins it.
- SM resumption: while `js->transport_down` the idle clocks are held at
  "now", so a long outage never causes an immediate ping on return.
- Leaving a room needs no cleanup call: every tick drops state of rooms that
  are no longer in `js->chats` or are marked left.

### 7.11 Room bookmarks (XEP-0402, XEP-0048) (implemented)

The saved chats (`PurpleChat`) of an account are its bookmarks: components
`room`, `server`, `handle` (nick) and `password`, the chat alias as the name,
and Pidgin's `gtk-autojoin` node setting as the auto-join flag (the UI shows
it; Pidgin joins such chats at sign-on).  A chat the sync created or
published carries the node setting `xmpp2-bookmark`.  Option
`bookmarks_sync` (default on) switches the module off, `bookmarks_group`
names the group for new chats.

- Mode: at `session_ready` the account's PEP service decides (`pubsub/pep`
  identity or the `urn:xmpp:bookmarks:1#compat` feature in the account
  disco#info, which Prosody puts on the bare JID, not on the domain).  With PEP the
  node `urn:xmpp:bookmarks:1` is fetched (all items).  `item-not-found` with
  compat means no bookmarks yet; without compat the XEP-0048 storage is read
  once (`jabber:iq:private`, `storage:bookmarks`) and used instead if it holds
  bookmarks, otherwise the PEP node is used.  Without PEP, or on any other
  error, the private storage is used; if that fails too, nothing is synced.
- `known` (room JID to bookmark) mirrors the server: fetched, notified or
  published.  Local chats are compared with it: a chat that differs from
  `known` (or is absent) is published, so the notification that echoes our
  own publish, equal to `known`, publishes nothing.  The first fetch applies
  server data to the list (the server wins; fields the bookmark does not
  carry are kept), removes chats marked `xmpp2-bookmark` whose bookmark is
  gone, joins auto-join rooms not yet in `js->chats` (so Pidgin's own
  sign-on auto-join is never doubled), and only then starts publishing.
- Live: `urn:xmpp:bookmarks:1+notify` is added to the caps by
  `jabber_pep_register_handler()`.  Events add, update or (retract) remove
  chats; a room is auto-joined on an event only when it is new or its flag
  turned on, so renaming a bookmark never re-joins a room the user left.
- Local to server: libpurple's `blist-node-added`, `blist-node-aliased` and
  `blist-node-removed` signals (connected on the first stream, handle of the
  module) schedule a comparison one second later (Pidgin sets the auto-join
  flag after it adds the chat) or retract at once on removal; libpurple has no
  signal for node settings and for edited chat components, so a 30 s
  comparison catches those.  Our own blist changes (`applying`) are never
  published back.  The signals are ignored for accounts that are no longer in
  the account list (deleting an account removes its chats; that must not
  retract bookmarks).  Closing the stream runs one last comparison.
- Passwords: a bookmark is stored in the clear on the server, readable by the
  PEP access list (whitelist) or, for XEP-0048, as private XML. A room
  password that was typed here is therefore never published
  (`x2_bookmark_limit_password()`): a published bookmark carries the password
  the server already had for that room (put there by another client, kept as
  it is and not overwritten), or none. A password in a bookmark from the
  server is applied to the local chat, so the other client's rooms still
  join. The comparison with `known` uses the same limited bookmark, so a
  local password does not make every comparison publish.
- XEP-0402 publish: `<publish node='urn:xmpp:bookmarks:1'>` with item id = room
  JID and a `<conference/>` (name, autojoin, `<nick/>`, `<password/>` only if
  the server had one, kept `<extensions/>` of the original), plus `<publish-options/>`:
  `pubsub#persist_items=true`, `pubsub#max_items=max`,
  `pubsub#send_last_published_item=never`, `pubsub#access_model=whitelist`.
  Removal is `<retract notify='true'>`.  A publish error is logged and the
  bookmark is tried again at the next comparison, at most three errors per
  session.
- XEP-0048: the last fetched `<storage/>` is kept; a bookmark replaces or adds
  its `<conference/>` there, a removal drops it, other children (`<url/>`,
  foreign conferences) stay, and the whole storage is written back.
- Migration (10): `x2_migrate_copy_blist()` copies chats and the auto-join
  flag but not `xmpp2-bookmark`: the clone's chats are plain local chats,
  merged with the server's bookmarks at the clone's first login and
  published if the server lacks them.

### 7.12 Fallback Indication (XEP-0428) (`core/fallback.c`)

Helper for the message-reference features (replies, retractions, 7.13 to
7.15). `x2_fallback_strip(message, for_ns, &removed)` removes the text that
`<fallback xmlns='urn:xmpp:fallback:0' for='NS'/>` marks in the first
`<body/>`: `<body start='S' end='E'/>` children give ranges in Unicode code
points (XEP-0426: S included, E excluded), a `<body/>` child without
attributes or a `<fallback/>` without children marks the whole body, a
missing start is 0 and a missing end the end of the body. Overlapping
ranges merge; fallbacks for other extensions are left alone, so a reply
fallback never hides a retraction notice or the other way round.

Safety: a range that is not a plain decimal number, has start > end or
reaches past the end of the body is ignored (nothing is cut for it), and a
body that is not valid UTF-8 is never cut. A sender can thus only hide text
of its own message, never produce a half character. After a strip the
XHTML-IM alternative is dropped, since it would be shown instead of the
plain text and still contain the fallback. `<subject/>` ranges are ignored
(the subject is the room topic). The removed text is returned so a reply
can still quote it; `x2_fallback_set_body()` replaces the body text the same
way. Marking is linear in the body: a code point is marked once (a skip
table leads to the next unmarked one), so any number of overlapping ranges
costs O(body + ranges) and not their product (200,000 ranges over a 400,000
character body took a second of `memset`). Unit tests:
`tests/unit/test_fallback.c` (UTF-8, combining marks, overlaps, invalid
ranges and numbers, a timed hostile stanza).

### 7.13 Message reactions (XEP-0444)

Module `msgref` (`ext/msgref.c`), in the inbound chain after `mam` (so live,
carbon and archive copies are deduplicated before it sees them) and before
`correction`. It shares the `corrlog` of `correction` (`x2_correct_state()`)
and adds to it the display name and a 120 code point excerpt of every message
with a body, under each id the message can be referred to by (`id`,
`origin-id`, trusted `stanza-id`), without replacing the author table.
Corrections are not recorded as originals.

Key spaces and caps of the log (`core/corrlog.c`): the ids the sender of a
message chose (`id`, `origin-id`, what corrections refer to) and the trusted
stanza-ids stamped by the archive or the room are different key spaces (a
stanza-id key starts with a line feed, which no peer JID and so no client id
can imitate), because "the first entry of a key stands": otherwise an
occupant could name its own message after a stanza-id it expects, and take
the authorship of that message for reactions and retractions. A reference in
a room (reaction, retraction, moderation, reply) looks only at the stanza-id
space; in 1:1 it looks at the peer's own ids first and then at the
stanza-ids of our own server. An id longer than 256 bytes
(`X2_CORRLOG_ID_MAX`) is not recorded and never found, so a hostile id
cannot make the log hold megabytes per entry.

The names shown in the notices (a nick, a contact alias, a moderator) are
cleaned like the quotes (`x2_msgref_clean_name()`: control characters and
line breaks become a space, bidi overrides are dropped, cut after 64 code
points), because a nick is the choice of any occupant and an override could
reorder the text around it.

Privacy: the module consumes reactions and retractions before
`serv_got_im()`, so neither libpurple's privacy check nor the
`receiving-im-msg` signal ever ran for them. The notice of a 1:1 peer that
`purple_privacy_check()` refuses is dropped, and a conversation is created
only for a contact of the buddy list: for a stranger, a room occupant or a
denied JID the line goes into the conversation that exists, or is dropped
with a debug message, so nobody can open a window by sending a reaction.
Messages of type `headline` are not handled by the module at all.

Ordering with the catch-up: a live message that arrives while the account
archive is syncing is queued by `mam` (6, step 3) and shown after the
catch-up. A bodyless message that `x2_msg_keeps_order()` accepts (a valid
`<reactions/>`, a retraction or a moderation) is queued like one with a body; other bodyless messages (chat states, receipts, markers) still pass at
once. `core/msg_order.c` is the only place that names these kinds (it asks
`x2_msgref_is_reference()`), so `mam` does not depend on `msgref`; a new kind
that must keep its order is added there. Otherwise an offline reaction would be handled before the message it
refers to (still in the queue), and shown as "to a message" without the quote.

Receive. A message with a `<reactions id=X>` is consumed whether or not it
has a body (some clients add a fallback body). Each `<reaction>` must pass a
cheap emoji guard (valid UTF-8, at most 64 bytes, no control or white space
characters, no ASCII letters, so keycaps pass), repeats are dropped, at
most 16 are kept. `X` is looked up in the log of the same conversation: in a
room it is the stanza-id stamped by the room (only trusted stanza-ids are
logged), in 1:1 the origin-id or id. The sender identity is the one used for
corrections (`x2_replace_sender()`): bare JID in 1:1, occupant-id (only from a
room that advertises `urn:xmpp:occupant-id:0`) or full JID in a room, so a
set survives a nick change.

The reaction set is the full set of that sender and replaces the previous
one (`core/reactlog.c`, 2048 entries): the same set again, e.g. the second
device or the archive copy of a live one, is silent; a set older than the one
accepted (delayed archive copy) is ignored. A new set is written as a system
line into the conversation of the message (the IM, the open room), logged
like a message, with the time of the reaction: "Alice reacted 👍 to: “quote
of the original…”" (or "to a message" when the original is not in the log),
and "You reacted…" for what we sent from another device (carbon or archive,
`dir == OUT`). An empty set is shown as "Alice removed their reactions to:
…", unless it repeats an earlier empty set. A reaction in a room needs a
sender nick; one from the room itself is dropped. Dedup with MAM is the
`mam` module's: a consumed message still has its key remembered.

Send. `/react EMOJI...` (`ext/msgref_cmd.c`, IM and room) sets our reaction
set on the newest message that came in the conversation from somebody else
(the room's stanza-id in a group chat, so a message of a room that stamps none
cannot be reacted to; origin-id or id in 1:1); emoji are separated by spaces,
`/react` alone takes ours back. The message is built by
`x2_reactions_new_message()`, gets an id and origin-id from
`x2_msg_prepare_outgoing()`, a `<store/>` hint in 1:1, and is sent. In 1:1 the
line is written at once and the message is remembered for the archive dedup
(`x2_mam_note_sent()`: a bodyless message is not covered by the mam outbound
hook); a room echoes our reaction and the echo writes the line. The module
advertises `urn:xmpp:reactions:0` because it can send them.

### 7.14 Message retraction (XEP-0424) and moderation (XEP-0425)

Same module and hook as 7.13. libpurple cannot delete a line that was
written, so a retraction is a notice, never a removal.

Receive. A message with `<retract xmlns='urn:xmpp:message-retract:1' id=X/>`
is consumed; its body is the XEP-0428 fallback for clients that do not know
retractions and is never shown (a `<replace/>` in it is ignored: it is only
a retraction). The experimental forms (`urn:xmpp:fasten:0` apply-to with
`urn:xmpp:message-retract:0` / `urn:xmpp:message-moderate:0`) are read too.

- By the author: accepted if `X` was logged in the same conversation from
  the same author as the retraction's sender: bare JID in 1:1, in a room
  occupant-id (7.16) else full JID, the rule of corrections (7.6). Notice:
  "Alice retracted a message: “quote…”" ("You retracted…" for our other
  device). Another author in the conversation: dropped (consumed, a warning
  in `xmpp2-msgref`), no notice. An original that was never logged (older
  than the session, or another conversation) cannot be checked: the notice
  names the retracting sender only ("Alice retracted a message"), never text.
  In a room the sender must be an occupant: a retraction from the bare room
  JID that is not a moderation is dropped. `X` is the room's stanza-id in a
  room (only trusted ones are logged) and the origin-id or id in 1:1.
- By a moderator (a `<moderated xmlns='urn:xmpp:message-moderate:1' by=.../>`
  child, XEP-0425): accepted only if the message is `type='groupchat'` and
  its `from` is exactly the bare JID of the room (`X2Msg::archive`): the
  room announces a moderation itself, an occupant's `room/nick` is not the
  room. Anything else is dropped with a warning, also a moderation in 1:1.
  Notice: "Message from Alice removed by moderator Bob (reason): “quote…”".
  The author's name and the quote come from the log (without them: "a
  message"), the moderator is the resource of `by` when `by` is in this
  room (else "a moderator"), the reason is cut to 120 code points.

The notice for a message is shown once per retracting sender (a bounded set
of 1024 conversation/id/sender triples), so the live copy, a carbon and the
archive copy do not repeat it. The sender is part of the key because a
retraction of an original that was never logged cannot be checked: a forged
one by another occupant must not use up the notice of the genuine author's
later retraction of the same id (a moderation, the room's own act, is keyed
without a sender). All names, quotes and reasons are escaped.

Send. `/retract` takes back our newest message of the conversation: in 1:1
the message's id (also its origin-id, as we send them alike), in a room the
stanza-id learned from the room's echo of that message (the outbound hook
remembers its origin-id, the echo carries it with the stanza-id), so it works
for messages sent in this session and echoed by the room. A correction is
not an original: the retraction names the first message (XEP-0424). The
message carries the retract element, `<fallback for=...>` without children
(whole body) with the body "/me retracted a previous message, but it's
unsupported by your client.", and a `<store/>` hint in 1:1. It gets an id and
origin-id directly, not through `x2_msg_prepare_outgoing()`: the outbound
hooks are for what the user wrote (the fallback must not become the next
`/correct` target, ask for a receipt, or emit the tick signal). Advertises
`urn:xmpp:message-retract:1` and `urn:xmpp:fallback:0`. Sending a moderation
(the XEP-0425 IQ) is not implemented.

### 7.15 Message replies (XEP-0461)

Same module and hook as 7.13, receive only. A message with `<reply id=X
to=.../>` keeps its body and gets a clean quote:

1. The fallback for `urn:xmpp:reply:0` is cut from the body (`x2_fallback_strip()`,
   7.12); the removed text is kept. Fallbacks for other extensions stay.
2. What the reply refers to is looked up by `X` in the log of the same
   conversation (the room's stanza-id in a room, origin-id or id in 1:1): its
   author as shown ("You" for our own messages, the nick in a room) and the
   start of its text (60 code points, one line). Without a log entry the
   quote is taken from the removed fallback text (">" markers and an
   "Anna wrote:" line removed), without a name; without either nothing is
   added, so a reply to a message we never saw is shown as the plain text.
3. The line `↪ Alice: “quote…”` and a newline are put before the text; the
   XHTML-IM alternative is dropped (it would be shown instead and holds the
   fallback). Both are plain text in `<body/>`, which the delivery code
   escapes, so nothing of the quoted message can become markup.

The reply module sits before `correction`: its "corrected: " prefix would
otherwise shift the fallback ranges, and a corrected reply reads
"corrected: ↪ Alice: “quote”…". The log keeps the reply's own text (without
the quote) for later quotes and reactions. The quote never comes from
another conversation: an id that is not in the conversation of the reply
gets no log quote. A fallback with an invalid range is left in the text (7.12).

Sending replies is not implemented (libpurple has no UI to pick a message),
so `urn:xmpp:reply:0` is not advertised; `urn:xmpp:fallback:0` is, since
fallbacks are understood.

### 7.16 Occupant id (XEP-0421) as the identity of a reference

Every check "was this written by the same person" in a room uses one
function, `x2_correct_sender()` (`ext/correct.c`): corrections (7.6),
retractions (7.14) and the reaction sets (7.13). In 1:1 it is the bare JID.
In a room it is `occ:<occupant-id>` when the message carries
`<occupant-id xmlns='urn:xmpp:occupant-id:0'/>` and the room advertises
`urn:xmpp:occupant-id:0` in its `disco#info`, else the full JID `room/nick`.

- Why the room must advertise it: only a room that implements XEP-0421
  strips an `<occupant-id/>` an occupant adds to its own message. Without
  that advertisement any occupant could claim another's id, so the element is
  ignored and the nick decides. The disco result is the one `mam_muc.c` asks
  before every join (`x2_mam_room_has_occupant_id()`); for an unknown room the
  nick is used.
- What it buys: the same occupant keeps its identity across a nick change,
  so it can still correct, retract and replace its reactions, and somebody
  who takes over an old nick is not taken for the author.
- Conservative where the two identities meet: an original recorded under a
  nick (written before the room stamped ids, or from a room that stamped
  none) is not matched by a later message with an occupant-id, and the other
  way round. The result is a refused correction or retraction, never an
  accepted forged one.
- A moderation does not depend on it: it is accepted from the bare room JID
  only (7.14); the moderator's occupant-id in `<moderated/>` is not used.

### 7.17 Displayed synchronization (XEP-0490), outgoing half (implemented)

Helper `ext/mds.c`, called from `ext/markers.c`; no registry entry of its
own (the state lives in the markers module's per-stream data, the module
hooks `server_info`, `account_options` and `inbound` of markers.c just
forward). The incoming half is out of scope: libpurple 2 has no API for a
prpl to clear the unread state of a conversation, so a `displayed` item
published by another device cannot mark anything read in Pidgin.

State: per conversation (bare contact JID, bare room JID, never a MUC
private message: `x2_mds_note()` skips senders with a resource and
`x2_mds_focused()` ignores a conversation named `room/nick` of a joined room,
whose bare JID is the room), the newest message with a body and a trusted stanza-id
(7.3) by `ts`, plus the archive that stamped it and what was last published;
at most 256 conversations, least recently updated dropped. `markers_inbound`
calls `x2_mds_note()` for every message (live, carbon, MAM, rooms), before
its own marker handling and whatever the presence subscription.

Trigger: the `conversation-updated` handler of markers.c (7.5) now accepts
IM and chat conversations. When Pidgin resets `unseen-count` to 0 it calls
`x2_mds_focused(name)` and, for IMs only, sends the 0333 `displayed`. The
publication is one PEP item in node `urn:xmpp:mds:displayed:0`, item id the
conversation's bare JID, payload `<displayed><stanza-id by=ARCHIVE
id=STANZA_ID/></displayed>` (by = our own bare JID for 1:1, the room JID for
groupchat), with publish-options `pubsub#persist_items=true`,
`pubsub#max_items=max`, `pubsub#send_last_published_item=never` and
`pubsub#access_model=whitelist` (`core/mds_proto.c`, unit tested; the form
comes from `core/pep_publish.c`, shared with the bookmarks, 7.11).

It is sent only if (a) the account option "Sync read state to other devices"
(`mds_sync`, default on) is set, (b) the disco#info of our own account
lists `http://jabber.org/protocol/pubsub#publish-options` (arrives through
`server_info` from our bare JID, so a foreign entity cannot switch it on),
(c) a trusted stanza-id is known, (d) it differs from the last one published
for that conversation, and (e) the conversation was not published less than
5 seconds ago (`X2_MDS_THROTTLE_SEC`; a held-back id goes out at the next
focus). An error reply to a publication (for example the node exists with
other settings) switches synchronization off for the session. Debug category
`xmpp2-mds`. Known limits: a message that arrives in an already focused
window does not reset `unseen-count`, so it is published at the next reset
(as in 7.5); the room's stanza-id is trusted only after the room's disco#info
advertised `urn:xmpp:sid:0` or MAM (7.3). Test: `integration-mds`.

### 7.18 Spam reporting with blocking (XEP-0377 and XEP-0191) (implemented)

Module `spam` (`ext/spam.c`, builder `core/spam_proto.c`), last in the
registry; its inbound hook only observes (always `X2_PASS`) and may sit
anywhere after `mam`, because it needs the unwrapped inner message of
carbons and archives. It remembers, per bare contact JID (never a MUC
private message), the newest incoming message with a body and a trusted
stanza-id (7.3), by `ts`, in a table capped at 256 contacts that drops the
least recently updated one. Entry points: the buddy list context menu
("Report Spam and Block", through the `buddy_menu` hook) and the `/spam`
command of a 1:1 conversation, which also covers strangers whose
conversation Pidgin opened without a roster entry. A MUC occupant menu is
not offered: libpurple 2 has no per-occupant menu hook for a prpl. Both
entry points refuse (`x2_spam_target_ok()`; the command says "Cannot report
this conversation", the menu entry is absent) our own account and any bare
JID that is a room we have joined or the service domain of one: the
conversation of a private message to an occupant is named `room@service/nick`,
and its bare JID is the room, so `/spam` there would block the whole room. A
room we have already left is not recognised.

Flow: `purple_request_action()` asks first (the text says whether the server
takes reports); Cancel does nothing. On confirmation one IQ set goes out,
`<block xmlns='urn:xmpp:blocking'><item jid=BARE><report
xmlns='urn:xmpp:reporting:1' reason='urn:xmpp:reporting:spam'><stanza-id
xmlns='urn:xmpp:sid:0' by=ARCHIVE id=ID/></report></item></block>` (XEP-0377
0.4.1, section 6; the stanza-id copy is omitted without a trusted one). The
JID is added to the libpurple deny list with `purple_privacy_deny_add(...,
local_only=TRUE)` so Pidgin's privacy dialog agrees and no second block IQ is
sent; the server's block push repeats it harmlessly. If the server answers
with an error the user is told and the block list is requested again, which
undoes the local change. A system line "Reported as spam and blocked." (or
"Blocked.") goes into an open conversation. The report is only added when the
disco#info of our server domain (the `server_info` hook, domain only)
advertises `urn:xmpp:reporting:1`; otherwise the same flow sends a plain
block and the menu entry reads "Block as Spam". Without `urn:xmpp:blocking`
(`JABBER_CAP_BLOCKING`) the menu entry is absent and `/spam` shows the
inherited "Server doesn't support blocking" error. Debug category
`xmpp2-spam`. Tests: `unit-spam_proto`, `integration-spam` (menu and `/spam`,
with and without the reporting feature; the Prosody 13 test server gets the
feature from `tests/server/mod_spam_reporting_stub.lua`, since its core has
no spam reporting module and its blocklist simply ignores the report).

### 7.19 Inline images from shared links (XEP-0066, XEP-0363)

Implemented in `core/inline_img.c` (which messages are an image link, magic
bytes, pixel size), `core/http_get.c` (request, response head, chunked body,
redirect rules) and `core/http_rx.c` (the receiver that decides about status,
redirects, type, caps and the end of a response); all pure and unit tested,
the receiver with responses fed in odd pieces,
`ext/httpget.c` (the GET client: sockets and timer around the receiver) and
`ext/inlineimg.c` (policy, queue, display, account options).

What counts: the trimmed body is exactly one link, without any other text
or white space, and if the message carries a `jabber:x:oob` `<url/>` it is
equal to the body (a message that shows one link and fetches another is not
shown as a picture); a message with an empty body and only an OOB URL also
counts, because `message.c` shows it as a link. The link must be `https`
(`http` only with the existing account option `allow_plain_http_upload`),
printable ASCII, at most 2048 bytes, and its path must end in `.png`,
`.jpg`, `.jpeg`, `.gif` or `.webp`: arbitrary links are never probed, which
also keeps link-preview style tracking out. `aesgcm://` (OMEMO media) is not
`https` and is left to lurch. Messages of type `error` and `headline` are
skipped.

Where links may point: never at this machine or a private network. A link
whose host is `localhost` or `*.localhost`, or an IP literal in 0/8, 10/8,
100.64/10 (CGNAT), 127/8, 169.254/16 (link-local, cloud metadata),
172.16/12, 192.168/16, multicast and reserved IPv4 space, `::`, `::1`,
fc00::/7, fe80::/10 and their IPv4-mapped forms (any spelling the resolver
reads: `127.1`, `0x7f.0.0.1`, `2130706433`; a numeric host that is no valid
address is refused too) is no candidate (`x2_upload_host_is_local()`), and
the same test applies to the first URL in `x2_http_get_start()` and to the
target of every redirect, so an image host or a sender cannot make a blind GET
reach a router, a printer or a local service, or make libpurple's certificate
prompt show a host the sender chose. Redirects also may not hop ports: the
target uses the default port of its scheme, or the port the request is
already on if it is the same host. Test hook (`-DXMPP2_TEST_HOOKS=ON`):
`XMPP2_TEST_ALLOW_LOCAL_IMG=1` lifts the host test, because the integration
tests fetch from the Prosody on localhost (they skip without the hooks).
Limits: a public name that resolves to a private address (DNS rebinding)
is not caught, because libpurple's proxy connect does not give the resolved
address; and libpurple 2 has no per-connection switch to make its TLS
certificate verification non-interactive, so an untrusted certificate of a
public image host still makes libpurple ask the user (the same as for
uploads).

Whose links (privacy: a fetch tells the image server our address, and the
account proxy applies as for every other connection): option
`inline_images` (default on) covers 1:1 messages from contacts in the buddy
list, and our own messages from other devices (carbons, archive) and from
this device (the outbound hook, so an uploaded file and a pasted link show
too); option `inline_images_rooms` (default off) covers room occupants and
private messages inside a joined room. Our own message reflected by a room
is ours and follows the first option: a live message under our nick is ours
(the room lets only one occupant hold a nick), but a delayed one (join
history, MAM) may come from an earlier holder of the nick, so it counts as
ours only if its `id` or `origin-id` is one we sent from this stream, or
its occupant-id (7.16, from a room that advertises it) is the one our live
messages carried; otherwise it is an occupant's message and follows the
rooms option. Anybody else (a stranger, a contact not
in the roster) never causes a fetch.

Ordering, and why the text is not held back: the message is delivered as
text through the normal path at once, and the picture is appended as a
separate line when the fetch is done (`PURPLE_MESSAGE_IMAGES |
PURPLE_MESSAGE_NO_LOG`, with `RECV`, or `SEND` (plus `REMOTE_SEND` for another
device) in the same conversation, `DELAYED` when the message was; the
timestamp is the message's). The alternative, `X2_DEFERRED` until the image
is there, would let a slow or dead image host delay the text, receipts,
markers, dedup bookkeeping and the MAM cursor, and would have to survive the
stream closing while a message sits in a queue; a follow-up line costs only
a picture that may arrive after later messages. The link text stays in the
log, the picture is not logged (`NO_LOG`) so the text log gets no empty
lines and no image files; the conversation is looked up again when the
picture arrives and a conversation the user closed meanwhile is not
reopened.

The image goes through `purple_imgstore_add_with_id()` and `<IMG ID="n">`
(Pidgin 2 renders it, scaled to the window), unreferenced right after the
write. Before libpurple's decoder sees the bytes, `x2_img_sniff()` checks the
magic bytes (PNG, JPEG, GIF, WebP) and reads the pixel size from the header
(JPEG: the first SOF marker; WebP: VP8, VP8L and VP8X), and refuses a picture
over 24 million pixels or 16384 pixels on a side, so a small file cannot
inflate into gigabytes. A GIF is walked block by block (cheap and bounded by
the file size): a frame outside the logical screen, more than 1000 frames
and an unknown block kind are refused, because the decoder allocates per
frame and the logical screen alone says nothing about them. The `Content-Type` is checked from the response head
(`image/png`, `jpeg`, `gif`, `webp`, or the generic `application/octet-stream`
or none, where the bytes decide); `image/svg+xml` and everything else is
refused before the body is read.

The GET client (`ext/httpget.c`, one object per request, non-blocking via
`purple_input_add()`): `https` through `purple_ssl_connect()`, so
libpurple's certificate verification and prompts apply (the same as for
uploads; an untrusted certificate makes libpurple ask the user), `http` only
when allowed. It sends `Accept-Encoding: identity` and refuses a response that
is encoded anyway, refuses a repeated or malformed `Content-Length`,
`Content-Length` together with chunked, and any `Transfer-Encoding` other than
`chunked`, and a head with a NUL byte (it would end a header early in the C
string code); an interim `1xx` head is skipped and its strings are freed
before the next parse (the head is parsed again from the start on every
feed, so a stale copy per feed would be a leak of megabytes per byte
received); it follows at most three redirects (`301`, `302`, `303`, `307`,
`308`; `Location` absolute or an absolute path) and never one to `http` unless
plain http is allowed, so a redirect cannot downgrade; it stops at a status
other than 200, a type it does not want and a `Content-Length` over the cap
before reading the body, caps the body while it streams (also without a
length and with chunked encoding), and has a 30 second deadline for the whole
request. The cap is account option `inline_images_max_kib` (default 5120,
clamped to 16 KiB .. 32 MiB). No URL, header or body is logged.

Queue: at most two fetches run at once and eight wait; when a ninth arrives
the oldest waiting one is dropped. A MAM catch-up of a hundred links therefore
fetches the newest ten and shows text for the rest. `stream_closing` cancels
the running fetches and drops the queue, while the account still exists.

Registry: `inlineimg` is last in the table (it needs to see only messages
that are delivered), with `account_options`, `stream_new`, `stream_closing`,
`stream_free`, `inbound` and `outbound`. It advertises no feature.

Known limits: a picture a link points to is fetched once per message (no
cache); no animation control or size hint (Pidgin scales large images);
extension-less links and other media (video, audio, PDF) stay plain links;
a link inside a sentence, or two links, stay plain; the picture is not in
the log and not shown again when history is reopened; an image
server on the local network or on this machine is not fetched (see above).
Tests: `unit-inline_img`, `unit-upload` (host classifier), `unit-http_get`, `integration-inline_images` (Prosody `http_file_share` over
https: contact, stranger, fake image, size cap, own message from another
device, MAM catch-up with the queue, rooms, a delayed message under our
nick from a previous holder, sign-off with fetches running).

### 7.20 Message styling (XEP-0393), receiving

Implemented in `core/styling.c` (the parser, pure, unit tested) and
`ext/styling.c` (the `body_html` hook, option and disco feature). It is not
an inbound-chain module: `message.c` asks the `body_html` hook when it turns
the `<body/>` of a delivered message into `jm->body` (5), so the text is the
one that is shown, after the whole chain ran (a correction has put its
"corrected: " prefix into it; the styling sees `corrected: *fixed*` and the
span after the blank is styled). With nothing to style the parser returns
NULL and `message.c` escapes the text exactly as before: a plain message
never goes through this code path's output.

Rules (XEP-0393 section 6): blocks first. A line that starts with three
graves opens a preformatted block that ends at a line of exactly three
graves or at the end of the parent block (the end of the enclosing
quotation, or of the message); nothing inside is styled. A run of lines
starting with `>` is a quotation: one `>` and one following blank (space or
tab) are removed from each line and the rest is parsed as blocks again, up to
8 levels (deeper `>` stay text). Every other line is plain text with spans.
A span is `*strong*`, `_emphasis_`, `~strike~` or a preformatted span in
graves. Its opener is at the start of the line (or of the enclosing span), after
white space (any Unicode White_Space or category Z, including NBSP and the
ideographic space), or after an opener of another kind (`*_x_*`); it is not
followed by white space and not by itself (`**` is no span); its closer is
the first same directive that is not preceded by white space, with text in
between (and may be followed by anything: `*strong*plain*`). Matching is
lazy, spans never cross a line, the same kind is never nested in itself
(`*a *b* c*` is one span `*a *b*`), different kinds nest (`*_x_*`), and
inside a preformatted span nothing is styled. A closing directive inside a
preformatted span or inside a link does not close an outer span, except that
a link may end in the directive (`_see https://example.org/x_`). Links (any
`scheme://` token, `xmpp:`, `mailto:`, `tel:`, `sip:`) at the start of a word
are never styled inside, so `https://example.org/a_b_c` is left alone.
Unmatched directives are plain text.

Output: libpurple's HTML subset. `*` is `<b>`, `_` `<i>`, `~` `<s>`, graves
and blocks `<font face="monospace">`, a quotation is gray (`#808080`) text
with its `&gt; ` marker. Lines are joined with `<br>`; every output line is
balanced markup of its own, so quotes and blocks nest without bookkeeping.
Decision: the directive characters stay visible, inside the tag of the text
they style (`<b>*strong*</b>`): XEP-0393 section 8 recommends it, it keeps the
text copyable as the sender typed it, and a mis-parse never hides a
character. The `>` of a quotation is shown with one space after it (a
line `>x` shows `> x`). Pidgin's `gtkimhtml` has no block quote, hence gray
text and the marker.

Security: the only markup in the result is the fixed tags above; every
character of the body goes through escaping of `&`, `<`, `>` and `"`
(an entity in the body is text: `&amp;` shows as `&amp;`, never decoded), in
spans, code, preformatted lines, quotations and links alike. Invalid UTF-8,
an empty body and bodies over 64 KiB are not styled (NULL), and the work is
bounded for every input: a closer search that failed is remembered per
kind, so text full of openers that never close stays linear, the look-back
for an opener (it runs at every position) is at most three directives
long and the cheap test of a link (a letter) comes before it, so 64 KiB
of `*_*_*_` renders in milliseconds instead of tens of seconds, and
quotation depth, span nesting (four kinds) and recursion are bounded.

Not styled: messages of type `error` and `headline`; messages with
`<unstyled xmlns='urn:xmpp:styling:0'/>` (the sender says the text only
looks like styling, as with `> _ <`); messages with an XHTML-IM `<html/>`
(its own formatting is shown, the plain body is the fallback); everything when
the account option `styling` (default on) is off. Disco: the feature
`urn:xmpp:styling:0` is advertised (the XEP says receivers MUST) while the
option is on, through the per-stream enabled callback of
`jabber_add_feature()`, so it changes the entity capabilities hash only when
the option is changed. Sending is unchanged: Pidgin's formatting buttons still
go out as XHTML-IM (`message.c`), and no styling directives are added to or
removed from what the user types; a user may type `*bold*` and receivers that
support styling show it, Pidgin's own display of the sent line is plain.

Known limits: only the receiving side; no `<unstyled/>` on send (a message
like `> _ <` is shown by a styling client as a quotation); a received
quotation is gray text, not an indented block; a line with directives never
becomes a link or a mention. Tests: `unit-styling` (the XEP examples,
nesting, code, blocks, quotations, links with underscores, emoji, NBSP,
escaping and hostile inputs, with a timing bound), `integration-styling` (rendered HTML through
the harness' `html=` and `htmleq=` filters; `<unstyled/>`, XHTML-IM,
correction, option off and the disco feature).

### 7.21 Direct TLS via SRV (XEP-0368)

`ext/directtls.c` implements the `connect` hook (5). It acts only when no
connect server is configured, "Use old-style SSL" is off, libpurple has SSL
support and the account option `direct_tls` ("Use Direct TLS via SRV
when available", default on) is set; otherwise the inherited
`_xmpp-client._tcp` path runs unchanged.

1. `_xmpps-client._tcp.<domain>`, then `_xmpp-client._tcp.<domain>`, with
   `purple_srv_resolve_account()` (proxy and DNS-leak settings honoured).
   The lookups run one after the other because the inherited close paths
   cancel only `js->srv_query_data`.
2. `core/srvmerge.c` merges both answers: each list stays in the
   resolver's RFC 2782 order (priority, then weighted shuffle), the merge
   interleaves by priority and puts direct TLS first on equal priority.
   Targets `.`, empty, or port 0 are dropped.
3. Targets are tried in order. Direct TLS: `purple_proxy_connect()` to the
   SRV target, then `purple_ssl_connect_with_host_fd()` with
   `js->certificate_CN`, which is the XMPP domain here. libpurple uses that
   host for SNI (GnuTLS `gnutls_server_name_set`, NSS `SSL_SetURL`) and for
   the certificate check (`tls_cached` verifier, subject name), so the
   certificate must name the domain, never just the SRV target. STARTTLS:
   the socket goes to `jabber_login_callback()` and the stream continues as
   before (connection security option applies).
4. A failed TCP connect or TLS handshake tries the next target. A rejected
   certificate (`PURPLE_SSL_CERTIFICATE_INVALID`, user said no or the
   verifier failed) stops at once with the usual SSL error. After the last
   target, `<domain>:<port option>` is tried, as the inherited code does.
   Then a connection error (or, while resuming, `jabber_stream_lost()`).

XEP-0198 resumption attempts call `jabber_stream_connect()` and so take the
same path; each attempt starts a fresh lookup. ALPN `xmpp-client` cannot be
set through the libpurple 2 SSL API; servers do not require it.

Downgrade: with "Use encryption if available" an attacker who blocks the
direct TLS port and strips STARTTLS gets a plaintext stream, exactly as
without XEP-0368. "Require encryption" (the default) refuses that.

Test hook (`-DXMPP2_TEST_HOOKS=ON`): `XMPP2_TEST_SRV` replaces both SRV
answers (`tls|tcp:HOST:PORT:PRIORITY:WEIGHT`, comma separated;
`integration-directtls` against Prosody's `c2s_direct_tls_ports`).

### 7.22 SASL SCRAM: SHA-256 and channel binding (RFC 7677, RFC 5929, XEP-0440)

`ext/sasl_scram.c` provides `jabber_auth_get_scram_mechs()` (declared in
the inherited `auth.h`, so `auth.c` is untouched) and replaces the
inherited `auth_scram.c`. Four `JabberSaslMech` entries, priorities 53 to
50, all above PLAIN (0): SCRAM-SHA-256-PLUS, SCRAM-SHA-1-PLUS,
SCRAM-SHA-256, SCRAM-SHA-1. `auth.c` picks the highest one the server
lists; their shared `start` then decides with what `auth.c` cannot know:

- Can this connection bind? Only over TLS, and only if the peer
  certificate yields a `tls-server-end-point` value (`core/certbind.c`:
  hash of the DER with the signature algorithm's hash, SHA-256 for MD5 and
  SHA-1; RSA PKCS#1 v1.5, ECDSA and DSA only, so RSA-PSS and EdDSA
  certificates do not bind). libpurple 2 has no DER accessor: the
  certificate is exported as PEM into a private temporary directory
  (`purple_certificate_export()`), decoded, and accepted only if its
  SHA-256 equals libpurple's fingerprint of the verified certificate.
  `tls-unique` and `tls-exporter` need TLS internals libpurple 2 does not
  expose.
- Availability: `purple_ssl_get_peer_certificates()` returns no
  certificate with libpurple's NSS plugin (Debian 13 and Ubuntu builds;
  checked against libpurple 2.14.14: an empty list after a successful
  handshake), so there `-PLUS` is never chosen and the flag is `n` or `y`
  as below with "cannot bind". The GnuTLS plugin returns the chain. The
  `tls_peers` certificate pool is no substitute: it keeps the first
  certificate it stored and is not updated when the server's certificate
  is renewed, so a binding computed from it would break the login after a
  renewal.
- Does the server offer `tls-server-end-point`? Only an XEP-0440
  `<sasl-channel-binding xmlns='urn:xmpp:sasl-cb:0'/>` listing it counts;
  a `-PLUS` mechanism without that list means `tls-unique` (RFC 5802) and
  is not used.
- A `-PLUS` mechanism is chosen only when both hold (GS2 header
  `p=tls-server-end-point,,`). Otherwise the best plain SCRAM mechanism,
  with GS2 flag `y` when we could bind but the server lists no `-PLUS` at
  all (a server that does support binding then fails the login: stripped
  `-PLUS` detected), else `n`. If the server lists only `-PLUS`
  mechanisms we cannot use, PLAIN takes over (with its usual rules).

`core/scram.c` builds and checks the messages. Usernames are SASLprep'ed
(`jabber_saslprep()`) and escaped (`=3D`, `=2C`); the client nonce is 24
bytes from `getentropy()`. The server-first-message must be `r`, `s`, `i`
in that order, optionally followed by well-formed extensions; `m=` is
refused, the nonce must start with ours and be longer, the salt must be
strict, non-empty base64, the iteration count must be 4096 (RFC 7677
minimum) to 1,000,000 (a hostile server must not freeze the UI with a
huge count). The server signature is compared in constant time; a
`<success/>` without a verified signature fails the login. A signature
sent as a challenge is checked there and answered with an empty
response; data repeated on the following `<success/>` is then ignored,
a second challenge fails the login. The
password copy, the salted password and every derived key are wiped
(volatile writes) as soon as they are no longer needed; GLib's `GHmac`
keeps its own key copy, which is freed without wiping.

Limits of the downgrade protection: the `y` flag catches a man in the
middle that strips every `-PLUS` mechanism, but one that rewrites the
XEP-0440 list (drops `tls-server-end-point`, keeps `-PLUS`) makes us send
`n`, which the server accepts; XEP-0440 has no integrity protection for the
type list (XEP-0474 would add it). Such an attacker already needs a
certificate the user accepted. Upstream `jabber_send_raw()` debug logging
hides `<auth/>` but not `<response/>`, so a debug log contains the client
proof (enough for an offline guess of a weak password, never the password
itself), as it did before.

Test server profiles: `sha1` (Prosody `password_hash = "SHA-256"`) and `cb`
(no `tls_server_end_point_hash`); `integration-scram` covers SHA-1 and
SHA-256 keys (with `-PLUS` when the SSL plugin exposes the certificate,
else plain SCRAM with `n`), no `tls-server-end-point` offer, and a wrong
password. The `-PLUS` path itself is covered by the unit tests and by a
check that the NSS export of a certificate decodes to the DER whose
SHA-256 equals libpurple's fingerprint.

### 7.23 Client state indication (XEP-0352)

`ext/csi.c`, account option `csi` ("Tell the server when idle (save
bandwidth)", default on). `stream_features` notes
`<csi xmlns='urn:xmpp:csi:0'/>` in our server's post-authentication
features (`x2_csi_features_offer()`: a features element that still lists
`starttls` or `mechanisms` is the unprotected one before TLS or before
authentication and is not believed), judged again by every features
element, so nothing a man in the middle put into the first stream survives
the TLS restart (a server that does not know the nonza could otherwise close
the stream on our `<inactive/>`). `presence_update` (5) runs on
every status and idle change: the wanted state is inactive when the
account is idle (`js->idle`, set by `jabber_idle_set()`) or its status
primitive is away or extended away, else active (`core/csi.c`). Idle and
away both mean nobody is at the screen; Pidgin's auto-away follows idle
anyway. A message with a body still arrives at once on Prosody
(`mod_csi_simple` holds only presence, chat states and similar noise).

When to send: a new session starts active on the server, so nothing goes
out until the user is idle or away; afterwards only changes. The state
belongs to the session and survives XEP-0198 resumption, but we cannot
know what the server kept, so after a resumption (the stream id changed
since the last decision; `jabber_sm_resume_resumed()` calls
`jabber_presence_send()`, which runs the hook) the wanted state is sent
again; both elements are idempotent. A full reconnect is a new
`JabberStream` and a new session. The elements are nonzas: sent with
`jabber_send_raw()`, never counted or queued by stream management, and
never sent before the roster (the hook only runs while connected).
`integration-csi` checks the session state in Prosody through
`prosodyctl shell` and the resumption path with `drop`.

## 8. Security rules (checklist for review and QA)

- Carbons: outer `from` must equal our bare JID exactly; `sent`: inner
  `from` bare JID must be ours; `received`: inner `to` bare JID must be ours.
- MAM results: outer `from` must be the queried archive (absent counts as our
  bare JID for the account archive only), `queryid` must match.
- MAM inner message, account archive: inner `from` or `to` bare JID must be
  ours. Room archive: inner `from` bare JID must equal the room JID, and the
  message is always delivered as groupchat into that room (never as a 1:1
  from a spoofed JID).
- Dedup keys: never derived from foreign `@id`; inner keys only from
  messages without a trusted stanza-id (7.3).
- stanza-id: trusted only when `by` matches the archive and the archive
  advertised support (per-stream flag, set from our account or room
  disco#info); otherwise ignored for dedup and cursors. Applies to live
  messages too.
- Service discovery: `server_info` only for our domain, our server's
  `disco#items` and our own bare JID; never for contacts or foreign
  domains (5).
- Corrections: sender must match the original sender (7.6).
- Occupant-id: used as the author identity only from a room that advertises
  `urn:xmpp:occupant-id:0`; one function for corrections, retractions and
  reactions (7.16).
- Retraction: only the author of the original (same conversation, same
  sender identity) may retract; a moderation counts only from the bare JID
  of the room it is in (7.14). A fallback body of a retraction is never
  shown. The notice is deduplicated per retracting sender, so a forged
  retraction of an unseen id does not hide the genuine one.
- Replies: the quoted message is looked up only in the conversation the
  reply came in; the quote is plain text in the body (escaped on delivery)
  and the fallback is cut only by valid ranges (7.12, 7.15).
- Message log (7.13): client chosen ids and trusted stanza-ids are separate
  key spaces (no pre-claiming of a stanza-id), ids over 256 bytes are not
  logged, names shown in notices are cleaned of control and bidi characters.
- Notices of consumed references (7.13): never create a conversation for a
  non-roster sender, drop them for a peer `purple_privacy_check()` refuses,
  and skip `headline` messages: they bypass `serv_got_im()` and with it the
  privacy checks.
- Reactions: the reaction target is looked up only in the conversation the
  message came in; the set is keyed by sender identity (occupant-id only
  from a room that advertises it, else the full JID). Everything shown
  (names, emoji, quotes) is markup-escaped; emoji are checked and limited.
- Fallback ranges (XEP-0428): a malformed, inverted or out-of-bounds range
  removes nothing; text that is not valid UTF-8 is never cut (7.12).
- Receipts only to roster contacts with subscription, never for MAM/carbons.
- Self-ping: an answer counts only if its IQ id is one we sent and its `from`
  is the occupant JID we pinged, or (errors only) the room's bare JID or its
  service domain; a result or error from anybody else is ignored, so a
  third party cannot make us rejoin or hide a lost room.  The rejoin uses the
  room's own stored settings and shows a fixed notice (no foreign text).
- Bookmarks: only our own account's data counts.  The fetch answer must come
  from our bare JID (or have no `from`), a notification must come from our
  bare JID (`pep.c` cuts the resource off before it calls the handler, so a
  message from one of our own other resources, the same account, passes; the
  server decides the `from` of a stanza to us); everything else is ignored.  A bookmark needs an
  item id (or `jid`) that is exactly `node@domain` (no resource, no white
  space or control characters, at most 1023 bytes, valid UTF-8) and passes
  the node, domain and resource preps used by joins; name, nick and password
  are bounded to 256 characters and stripped of control characters (an
  over-long password is dropped, not cut), at most 500 entries are taken.
  Nothing from a bookmark reaches a conversation.  A chat is only removed on
  a retraction or at the first fetch if it carries `xmpp2-bookmark`.
- MDS: only stanza-ids that passed the trust rule of 7.3 are published, never
  a foreign `@id`; the item id is the bare JID of a conversation, and a MUC
  private message conversation publishes nothing (it would mark the room's
  last message as displayed); publication needs the capability seen in our own
  account's disco#info; nothing is read from the node (no incoming half), so
  no remote device can change local state.
- Spam reports: only on explicit user confirmation, never automatic; only to
  our own server, to whom the user's own block would go anyway; the reported
  JID is the bare JID of the conversation or buddy, never taken from message
  content; the stanza-id copy is only a trusted one (7.3) of that contact.
  Never our own account, a joined room or its service (the bare JID of a
  private message conversation in a room is the room).  Nothing from a
  contact is written into a conversation unescaped.
- Upload: only the three allowed PUT headers, strip CR/LF from all header
  values, HTTPS GET URLs only unless the account allows plaintext.
- Styling (7.20): the body text is escaped character by character, the
  only markup is fixed tags; `<unstyled/>`, XHTML-IM, `error` and
  `headline` messages are not styled; input is bounded (64 KiB, depth 8,
  linear scans: the opener look-back is capped at three directives, a timed
  unit test feeds 64 KiB of hostile directive soup).
- Inline images (7.19): fetch only for contacts in the roster and our own
  messages (rooms by option, default off); never from a local or private
  host (localhost, loopback, RFC 1918, link-local, CGNAT, unique-local), in
  the first URL and in every redirect target, and no port hopping on a
  redirect (DNS rebinding and the interactive TLS prompt of libpurple 2
  remain, see 7.19); a delayed room message under our nick is ours only
  by a sent id or our occupant-id, not by the nick alone; the body must be exactly the
  one link (and equal to the OOB url if there is one); https only unless
  the plaintext option is on, also across redirects (three at most); a
  size cap, a deadline and a pixel cap; magic bytes and header size checked
  before the image reaches the decoder (GIF frames inside the screen, at
  most 1000); no URL or body in the logs.  A
  response head with a NUL byte is refused and an interim `1xx` head never
  survives into the next parse (no per-feed leak).
- SCRAM (7.22): server nonce must extend the client nonce; iteration
  count 4096..1,000,000; unknown mandatory extensions and malformed or
  reordered attributes refused; server signature compared in constant
  time and required before `<success/>` is accepted; secrets wiped; `-PLUS`
  only with a verified `tls-server-end-point` value, `y` flag when the
  server lists no `-PLUS`.
- CSI (7.23): the feature is taken only from the stream features after TLS
  and authentication (not from a features element that lists `starttls` or
  `mechanisms`), and re-judged on every features element, never sticky;
  nothing from contacts is involved.
- Direct TLS (7.21): the TLS host (SNI and certificate check) is always the
  XMPP domain, never an SRV target; a rejected certificate never falls back
  to another target.

## 9. Persistent state

Chosen: one GKeyFile per account at
`purple_user_dir()/xmpp2/<purple_escape_filename(purple_account_get_username())>.state`
(the full username including resource, so two accounts for the same bare JID
never share a file). The directory is created with
`purple_build_dir(dir, 0700)`. Written atomically with `purple_util_write_data_to_file_absolute()`
(temp file plus rename), debounced 2 s, flushed on disconnect and unload,
deleted on the `account-removed` signal. Prpls load before
`purple_accounts_init()` registers that signal, so `ext/mam.c` connects it
from a zero timeout armed in `plugin_init` (it runs once the main loop
does) or on the first stream, whichever comes first.

```
[archive user@example.org]
cursor=1a2b...           ; last delivered stanza-id
cursor_ts=1763540000     ; its timestamp, fallback for item-not-found
ring=O:out:bob@x:uuid1;O:in:carol@x:abc;...   ; last 256 non-S keys
[archive room@conference.example.org]
cursor=...
cursor_ts=...
[meta]
initial=cursor-only      ; set by migration
version=1
```

Why not `purple_account_set_string()`: room cursors are an unbounded,
dynamic key set; live MUC traffic updates cursors constantly; every account
setting change rewrites all of `accounts.xml` (which holds passwords) via
libpurple's 5 s save timer. A separate small file is cheap to write, safe to
delete (resets to the first-run rule), and testable in `core/store.c` with a
temp path. Account-level user choices (`mam_initial_days`,
`mam_muc_threshold_days`, notices) are normal account options.

## 10. Migration from prpl-jabber (M8, done)

`ext/migrate.c` (module, startup offer, action, the loop over the
originals), `ext/migrate_clone.c` (one account), `ext/migrate_blist.c`
(buddy list entries) and the pure `core/migrate_map.c` (option mapping,
username equality). Libpurple loads protocol plugins during
`purple_plugins_probe()`, before the accounts are loaded (`core.c`), so
`plugin_init` only arms a 2 s `purple_timeout_add_seconds()`; it fires in the
main loop with the accounts and, in Pidgin, the buddy list window present.

- Offer once, only when `purple_core_get_ui()` is `"gtk-gaim"` (Pidgin's
  historical UI id, `pidgin/pidgin.h` 44; Finch, the harness and other UIs
  never get an unsolicited dialog) and the pref
  `/plugins/prpl/xmpp2/migration_never` is false: if some `prpl-jabber`
  account has no `prpl-xmpp2` twin, `purple_request_action()` asks "Copy N
  XMPP accounts to XMPP (xmpp2)?" with Copy, Not now, Never. Never sets the
  pref, Not now does nothing (asks again next start). Test hook (only in
  `-DXMPP2_TEST_HOOKS=ON` builds): the pref
  `/plugins/prpl/xmpp2/migration_offer_any_ui` makes any UI get the offer.
- The same copy is available as the action "Copy XMPP accounts to
  xmpp2..." in two places. (a) The prpl action (`jabber_actions()`), in the
  menu of every connected xmpp2 account, every UI. Pidgin shows prpl actions
  only for a connected account of that prpl (`gtkblist.c` 8249), so after
  "Never", or with no xmpp2 account, it cannot be reached. (b) A plugin
  action under Tools > Plugin Actions > XMPP (xmpp2), which needs no
  account. Pidgin's Tools menu skips protocol plugins
  (`pidgin_blist_update_plugin_actions()`), so `plugin_init` registers a
  second, standard-type plugin with `purple_plugin_new()` and
  `purple_plugin_register()`: id `core-xmpp2-migrate`, flag
  `PURPLE_PLUGIN_FLAG_INVISIBLE` (not in the plugin list, not saved, cannot be
  unloaded by the user), no path, loaded at once and destroyed in
  `plugin_uninit` (its `PurplePluginInfo` lives in our module, so it must go
  before the module does). Both entries ask first (Copy, Cancel), tell the
  result with `purple_notify_info()`, and say so when there is nothing to
  copy.
- Clone: username (JID and resource), saved password (only if the original
  remembers it; never logged), alias, user info, buddy icon path, the
  account avatar (`purple_buddy_icons_find_account_icon(orig)` and
  `purple_buddy_icons_set_account_icon(clone, copy)`, so the clone publishes
  the same picture), check-mail flag, proxy info, and each setting of `x2_migrate_map_options()`: the
  options of the loaded prpl-jabber (`protocol_options`) that xmpp2 declares
  under the same key with the same kind (string or list, int, bool). A value
  a list option does not offer is skipped. libpurple cannot tell "unset" from
  "default", so a getter is called twice with two different defaults: equal
  answers mean the value is stored. Options that only one side has
  (`unknown_to_xmpp2`) are dropped.
- Buddy list (`migrate_blist.c`): groups are shared, every contact that has a
  buddy of the original gets a contact of the clone with the same group,
  local aliases (buddy and contact), and every `PurpleChat` (room bookmark)
  is copied with its components, alias and Pidgin's auto-join and persistent
  flags. Buddies are only added locally, nothing is sent: the roster is
  server side and refreshes at the first login. Not copied: buddy notes,
  pounces, contacts merged with buddies of other accounts.
- Enable: the original is always disabled (`purple_account_set_enabled(orig,
  ui, FALSE)`, which also signs it off); the clone is enabled afterwards only
  if the original was enabled (the same full JID twice would make the server
  kick one session with a resource conflict, in a loop). Never deleted.
  Idempotent: an account is skipped when a `prpl-xmpp2` account with the
  same bare JID exists (case-insensitive, the resource is ignored: it is only
  how the account logs in, and a second session with it would conflict), so
  two prpl-jabber accounts that differ only in the resource get one copy.
- State: `[meta] initial=cursor-only` is written to the clone's state file
  at creation (9), so the first catch-up only stores a cursor and shows no
  history (7.2).
- Logs: libpurple derives the log directory from the prpl's `list_icon()`
  (`log.c` 350) and the normalised username, which drops the resource. We
  return `"jabber"`, so the clone writes to the same `logs/jabber/<bare
  jid>/` and the history viewer shows one continuous history.

## 11. Icons and UI

`list_icon()` returns `"jabber"`: Pidgin resolves
`pixmaps/pidgin/protocols/<size>/jabber.png`, already installed, and the log
directory stays shared (10). No icon files to ship. Users who keep both
accounts tell them apart by the protocol name in the account list.

## 12. Testability

Test contract (fixed by the tech lead): `ctest` labels

| Label | Needs | Where it runs |
|---|---|---|
| `unit` | nothing (no network) | distro build containers (Debian 13, Ubuntu 24.04, Fedora) |
| `smoke` | pidgin + xvfb | CI host job |
| `integration` | podman Prosody | CI host job; exit 77 means skipped |

Ownership: `tests/unit/` belongs to the engineer of each feature; the rest
of `tests/` belongs to QA.

- Unit (`tests/unit/`, GLib GTest, label `unit`): every `core/` file, fed with
  XML strings through `xmlnode_from_str()`. Links libpurple for `xmlnode`
  only; no `purple_core_init()`. Covers forged carbons, stanza-id `by`
  checks, `<fin>` parsing, dedup LRU eviction, store round-trip and
  corruption handling, PUT request building and header sanitising.
  `test_msgctx.c` also runs the real `ext/ext.c` and `ext/msgctx.c` against
  a test module table (`X2_EXT_TEST_TABLE`) with stubbed delivery: stanza-id
  trust, delay precedence, `X2_DEFERRED` dup/redeliver ownership, priv
  slots. Criticals are fatal in unit tests; expected ones are announced with
  `g_test_expect_message()`.
- Memory checks: `cmake -DXMPP2_SANITIZE=ON` builds everything with ASan and
  UBSan; run `ctest -L unit` there (the sanitized plugin does not load into
  a normal Pidgin, so skip `smoke`). `valgrind --leak-check=full` on the
  `test-*` binaries works on a normal build too.
- Integration (`tests/integration/`): the existing `xmpp2-harness`
  (nullclient-style, line script) against Prosody 13 in podman, with
  `peer.py` (slixmpp) as the other party or as a second device of the same
  account. Needed harness extensions are listed in PLAN.md M1.
- Smoke (`tests/smoke/`): Pidgin under Xvfb loads both prpls.
- Every feature milestone ships its unit tests and at least one
  integration script; CI runs `unit` on Debian 13, Ubuntu 24.04, Fedora and
  `smoke` plus `integration` in the host job.
