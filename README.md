# purple-xmpp2

> [!WARNING]
> **Early development (v0.2).** This is an unofficial third-party
> plugin and is not part of Pidgin.

`purple-xmpp2` is an XMPP protocol plugin (`prpl-xmpp2`, shown as **XMPP
(xmpp2)**) for Pidgin 2.14 and other libpurple 2 clients. It is forked from
Pidgin's built-in jabber plugin and adds the modern XMPP features the built-in
plugin lacks.

## Why

The built-in XMPP plugin only shows messages that arrive while you are online
and connected. Messages sent while Pidgin was closed, or delivered to your phone
or another client, never appear. purple-xmpp2 fixes that with **XEP-0313
Message Archive Management (MAM)**: on connect it fetches what you missed from
the server archive and shows it in the right conversation, in order, once.

## Features

| Feature | XEP | Status |
| --- | --- | --- |
| Everything the built-in XMPP plugin does, except the dropped parts below | | Inherited (forked from Pidgin 2.14.14) |
| Message archive catch-up | XEP-0313 | 1:1 chats and group chats. Offline and other-device messages appear on login with their original time; room history on join comes from the room archive instead of replayed legacy history |
| Message carbons | XEP-0280 | Messages you send or receive on other devices show up here |
| Stream management | XEP-0198 | Batched acks, no blind resend of unacked messages. Since v0.2: after a network drop the session is resumed silently (the account stays online, rooms stay joined, unacked messages are resent or reported); if the server cannot resume, unacked messages are reported and the normal reconnect with archive catch-up follows |
| HTTP file upload | XEP-0363 | Used for sending files; falls back to SI file transfer when the server has no upload service |
| Delivery receipts | XEP-0184 | Sent and received; optional notice line, signal `xmpp2-receipt` |
| Chat markers | XEP-0333 | 1:1 chats: `displayed` is sent when you focus the conversation; signal `xmpp2-marker` |
| Displayed sync to other devices | XEP-0490 | Focusing a 1:1 chat or room publishes the newest message as read, so Gajim, Conversations or Dino mark it read too. Outgoing only (Pidgin cannot be told to clear its unread state); account option "Sync read state to other devices" (default on) |
| Message correction | XEP-0308 | Corrections show as a new "corrected:" line; `/correct TEXT` fixes your last message |
| Message reactions | XEP-0444 | Reactions appear as a notice line ("Alice reacted 👍 to: “…”") in 1:1 chats and rooms; `/react EMOJI ...` reacts to the last message received, `/react` alone takes yours back |
| Message retraction, moderation | XEP-0424, XEP-0425 | A retracted or moderated message is announced by a notice line (the original line stays, libpurple cannot delete it); `/retract` takes back your last message |
| Message replies | XEP-0461 | A reply shows one quote line (`↪ Alice: “…”`) of the message it answers instead of the sender's fallback quote; replying from Pidgin is not possible yet |
| Occupant id | XEP-0421 | In rooms that advertise it, the same person keeps its identity across a nick change for corrections, reactions and retractions |
| MUC self-ping | XEP-0410 | A joined room that has been quiet for 10 minutes is pinged through your own occupant JID. If the room no longer knows you (server restart, lost session), it is rejoined silently, the archive fills the gap and one notice is shown |
| Room bookmark sync | XEP-0402, XEP-0048 | Saved chats of the buddy list are your bookmarks on the server: bookmarks you add on another device appear (and auto-join rooms are joined), chats you add, rename or remove here are published, and changes elsewhere arrive live. Servers without PEP bookmarks use the older private XML storage |
| Spam reporting | XEP-0377, XEP-0191 | Buddy menu "Report Spam and Block" and `/spam` in a 1:1 conversation (also for strangers) ask first, then block the contact and, if your server supports it, report them as spam with their last message's id. Servers without reports get a plain block |
| Message styling | XEP-0393 | New in v0.3: `*bold*`, `_italic_`, `~strike~`, `` `code` ``, code blocks and `> quotes` from other clients are shown formatted; see [Message styling](#message-styling) |
| Inline images | XEP-0066, XEP-0363 | New in v0.3: a message that is one image link (usually an upload) shows the picture below the link; see [Inline images](#inline-images) |
| Direct TLS via SRV | XEP-0368 | New in v0.3: `_xmpps-client._tcp` and `_xmpp-client._tcp` are both looked up and tried in priority order, direct TLS first on a tie, falling back to the next target on failure; the certificate is checked against your XMPP domain |
| SCRAM-SHA-256 and channel binding | RFC 7677, RFC 5929, XEP-0440 | New in v0.3: SCRAM-SHA-256-PLUS > SCRAM-SHA-1-PLUS > SCRAM-SHA-256 > SCRAM-SHA-1 > PLAIN; `-PLUS` binds the login to the server's TLS certificate (`tls-server-end-point`) when the server offers it and libpurple's SSL plugin exposes the certificate (the GnuTLS plugin does; the NSS plugin of Debian and Ubuntu does not, so there plain SCRAM is used) |
| Client state indication | XEP-0352 | New in v0.3: while you are idle or away the server is told `<inactive/>` and may hold back presence and typing noise (saves bandwidth and battery); `<active/>` when you are back |
| Account migration from the built-in plugin | | Copies accounts, buddy list and room bookmarks |
| Delivery and read ticks in Pidgin | XEP-0184, XEP-0333 | Optional Pidgin plugin `pidgin-xmpp2-ticks` (new in v0.2.0): ✓ after your sent line when delivered, ✓✓ when displayed; see [Ticks in Pidgin](#ticks-in-pidgin) |

### How offline messages work

On connect, the plugin asks the server archive for everything newer than the
last message it saw, then shows those messages with their original timestamps.
One-to-one offline and delayed messages are flagged as delayed
(`PURPLE_MESSAGE_DELAYED`). Duplicates (a message seen live, via a carbon, and
via the archive) are removed using the server's stable ids.

A new XMPP (xmpp2) account has no stored position, so its first sync fetches the last
`mam_initial_days` days (default 1, set 0 to fetch nothing and just record the
position). An account migrated from the built-in plugin does no history replay:
its first sync only records a position, so you get no duplicates next to the old
plugin's logs. Joining a room fetches only what you missed; if the stored
position is older than `mam_muc_threshold_days` (default 2) or missing, only the
latest page of the room archive is fetched. Large catch-ups are capped per
login, with a notice in the conversation.

Your server must support MAM (Prosody `mod_mam`, ejabberd `mod_mam`, and so on).
Without it the plugin behaves like the built-in one.

### Message styling

Other clients (Conversations, Gajim, Dino, Monal) send simple markup as plain
text: `*strong*`, `_emphasis_`, `~strike through~`, `` `monospace` ``, a
fence of three backticks for a block of code, and lines starting with `>` for a
quote. This plugin shows it formatted: bold, italic, struck through,
monospace, quotes in gray. The markup characters stay visible, as the XEP
recommends, so what you copy is what was typed. Messages that say they are not
styled (`<unstyled/>`) and messages with their own formatting (XHTML-IM from
Pidgin and other libpurple clients) are left alone, as is everything with
**Show message styling in received messages** off. Links with underscores
are not touched. What you send does not change: Pidgin's formatting
buttons still send XHTML-IM; text you type with `*stars*` is displayed
formatted by receivers that support styling, not in your own window. The
feature `urn:xmpp:styling:0` is announced while the option is on.

### Inline images

A message whose text is exactly one link to a picture (`.png`, `.jpg`, `.gif`
or `.webp`, `https`), as sent by clients after a file upload, shows the picture
in the conversation, below the message. The link is shown at once as always; the
picture is added when it has been downloaded, so a slow image server never
delays messages. It is not written to the log (the link is).

Fetching a picture tells the server that hosts it your IP address, like
clicking the link. So by default it only happens for contacts in your buddy
list and for your own messages (also from your other devices); for rooms turn
on **Show images from links inline (rooms)**. Other links, links inside a
sentence and other file types stay plain links. Only PNG, JPEG, GIF and WebP
are accepted, checked by content, up to the size limit and at most 24 megapixels;
`https` only (plain `http` needs **Allow unencrypted file upload**), at most
three redirects, never to `http` and never to another port. Links to this
machine or your own network (`localhost`, `127.0.0.1`, `192.168.x.x`, `10.x.x.x`
and the like) are never fetched, so a link cannot make the client poke at your
router or a local service. After a catch-up of many messages only the
newest ten pictures are fetched. Encrypted media (`aesgcm://`) is not touched.
Needs a server certificate libpurple trusts, as for uploads.

### Account options

Beyond the usual XMPP options (connection security, port, connect server, file
transfer proxies, custom smileys), the Advanced tab has:

| Option | Default | Meaning |
| --- | --- | --- |
| Days of history to fetch on first login | 1 | `mam_initial_days`; 0 means none |
| Days a room's history position stays valid | 2 | `mam_muc_threshold_days` |
| Show delivery and read notices | off | Prints "Message delivered." style lines in the conversation |
| Allow unencrypted file upload | off | `allow_plain_http_upload`; permits `http://` upload slots |
| Resume the session after a network drop | on | `sm_resume`; XEP-0198 resumption as a silent reconnect |
| Sync room bookmarks with the server | on | `bookmarks_sync`; see [Room bookmarks](#room-bookmarks); room passwords typed here are not uploaded |
| Put synced room bookmarks in this group | Bookmarks | `bookmarks_group`; buddy list group for chats created by the sync |
| Sync read state to other devices | on | `mds_sync`; publishes what you read (XEP-0490), outgoing only |
| Show message styling in received messages | on | `styling`; XEP-0393 |
| Show images from links inline (contacts) | on | `inline_images`; roster contacts and your own messages |
| Show images from links inline (rooms) | off | `inline_images_rooms`; room occupants |
| Limit inline images to this size (KiB) | 5120 | `inline_images_max_kib`; 16 to 32768 |

### Room bookmarks

With the option on, the saved chats of the account in your buddy list (Pidgin:
Buddies, Add Chat, or "Add this chat to my buddy list" when joining) are your
bookmarks on the server (XEP-0402, or XEP-0048 private storage if the server
has no PEP bookmarks). On login the server's bookmarks are added to the buddy
list in the group "Bookmarks" with their name, nickname, password and auto-join
flag, and the auto-join rooms are joined. Chats you add, rename, change
(nickname, "Auto-join") or remove afterwards are published within
about half a minute; other devices' changes arrive live (XEP-0402 servers).
Chats that exist only here are published at the first sync. Room passwords
typed here are never sent to the server (bookmarks are stored in the clear
and readable by your PEP access list): a password a bookmark already has on
the server, set by another client, is read and kept; passwords you set here
stay on this device. A chat is only
deleted because its bookmark was removed elsewhere if the sync created or
published it; the server's values win when both sides differ. A chat you
remove while the account is offline comes back at the next login, because the
server still has its bookmark: remove chats while connected.
| Tell the server when idle (save bandwidth) | on | `csi`; XEP-0352 inactive while idle or away |
| Use Direct TLS via SRV when available | on | `direct_tls`; XEP-0368, only when no connect server is set and "Use old-style SSL" is off |

### Limitations

- Stream resumption only covers drops the plugin sees itself (socket error,
  server closed the connection, ping timeout). When NetworkManager reports the
  network as down, Pidgin signs every account off on purpose, so the session
  is not resumed: Pidgin logs in again when the network is back and MAM fills
  the gap.
- If resumption fails (server restarted, session expired, or two attempts
  within the server's limit failed), the account goes offline and Pidgin
  reconnects normally: rooms are rejoined, MAM fills the gap, and messages the
  server had not confirmed are reported as "may not have been delivered".
- Ticks for receipts and markers need the separate `pidgin-xmpp2-ticks` Pidgin
  plugin; other libpurple clients get the optional notice line and the
  signals. Ticks only appear on lines sent from this Pidgin while the
  conversation is open, not on history, carbons from other devices, or group
  chats.
- A corrected message appears as a new line, not an in-place edit.
- Room bookmarks: with the XEP-0048 fallback there are no live updates (a
  change from another device shows at the next login) and the storage is
  rewritten as a whole, so two devices saving at the same moment can lose
  one change. Name and nickname containing spaces are fine; only plain
  `room@service` bookmarks are used, other entries are left alone.
- File upload needs a server with XEP-0363 over `https` (or the opt-in above).
  The file is streamed from disk with progress in the transfer window; the
  server's size limit is checked before sending. An upload that moves no data
  for 60 seconds fails; you can also cancel it in the transfer window. The file
  is read with a blocking `fread()` per 64 KiB chunk, so a file on a very slow
  or stalled disk or network share can stall the Pidgin UI during that read.
- A reaction is a notice line, not a badge under the message. In a room you
  can only react to messages the room stamped with an id (rooms with message
  archive, XEP-0359).
- A retracted or moderated message stays in the window and the log; a notice
  follows it. Moderating a message from this plugin is not possible yet, only
  receiving a moderation. `/retract` takes back messages sent in this
  session.
- Replies are received as a quote line; there is no way to send one yet.
  Formatting (XHTML-IM) of a reply is dropped, as of a correction.
- No OMEMO or other end-to-end encryption.
- Dropped from the fork: Google Talk extensions, Jingle (voice and video), BOSH,
  Cyrus SASL, and DIGEST-MD5. Use the built-in plugin if you need them.
- Requires libpurple 2.14 or newer (tested on 2.14.12 and 2.14.14).
- Two accounts of the built-in plugin that differ only in their resource count
  as one account for the migration: it makes one copy per bare JID.

See [docs/PLAN.md](docs/PLAN.md) for the roadmap,
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the design, and
[docs/GAJIM-COMPARISON.md](docs/GAJIM-COMPARISON.md) for the feature gap.

## Install

### Debian 13 and Ubuntu 24.04

Download the `.deb` for your distribution from the
[GitHub Releases page](https://github.com/adrighem/purple-xmpp2/releases) (the
primary install path) and install it:

```sh
sudo apt install ./purple-xmpp2_<version>_<debian-13|ubuntu-24.04>_amd64.deb
# optional, Pidgin only: delivery and read ticks
sudo apt install ./pidgin-xmpp2-ticks_<version>_<debian-13|ubuntu-24.04>_amd64.deb
```

A signed APT repository on GitHub Pages is coming soon.

### Fedora

```sh
sudo dnf install ./purple-xmpp2-<version>-1.<dist>.x86_64.rpm
# optional, Pidgin only: delivery and read ticks
sudo dnf install ./pidgin-xmpp2-ticks-<version>-1.<dist>.x86_64.rpm
```

### From source

```sh
sudo apt install build-essential cmake pkgconf libpurple-dev libglib2.0-dev \
  libxml2-dev libidn-dev   # Fedora: see CONTRIBUTING.md
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

This installs `libxmpp2.so` into libpurple's plugin directory
(`pkg-config --variable=plugindir purple`). When the Pidgin development files
are installed (`pidgin-dev`, Fedora `pidgin-devel`), it also builds and
installs `pidgin-xmpp2-ticks.so` into Pidgin's plugin directory
(`pkg-config --variable=plugindir pidgin`); `-DXMPP2_PIDGIN_PLUGIN=OFF` skips
it, `ON` makes it required. The protocol plugin itself never needs GTK. For a per-user install without
root, use `cmake -B build -DXMPP2_PLUGIN_DIR=$HOME/.purple/plugins` and
`cmake --install build`. Fully quit and restart Pidgin, then
look for **XMPP (xmpp2)** under Accounts, Manage Accounts, Add.

## Using it

### Migrating an existing XMPP account

In Pidgin, the plugin offers to copy your built-in XMPP accounts to XMPP (xmpp2)
when it loads (choose "Copy", "Not now", or "Never"). Other libpurple clients do
not get this offer. You can run it later in Pidgin from **Tools, Plugin
Actions, XMPP (xmpp2), Copy XMPP accounts to xmpp2...**, which works without
any xmpp2 account and after "Never". Other clients, and Pidgin once an xmpp2
account is online, also have it in that account's action menu. (Pidgin shows
an account's actions only while it is connected.)

The copy takes the account settings, buddy list entries and room bookmarks. The
originals are kept but disabled (a disabled original stays disabled in the
copy). An account counts as already copied when an xmpp2 account with the same
bare JID exists, whatever its resource. The copy replays no history, as described above. Passwords are copied
only if they are saved. You can also add an **XMPP (xmpp2)** account by hand with
the same username, domain, and password. Do not run both accounts at once: two
sessions with the same resource conflict, so give the new account a different
resource.

### Ticks in Pidgin

With the `pidgin-xmpp2-ticks` package installed, enable **XMPP2 Delivery
Ticks** under **Tools, Plugins**. In 1:1 conversations of XMPP (xmpp2)
accounts, a line you send gets a grey ✓ at its end when the contact's
client confirms delivery (XEP-0184 receipt or a `received` marker) and a blue
✓✓ when it reports the message as displayed (XEP-0333). The plugin's
**Configure Plugin** dialog switches ticks off or picks a style: check marks,
ASCII (`+`, `++`), or words (`(delivered)`, `(read)`). Contacts whose client
does not support receipts or markers never send them, so their lines stay
without ticks. Ticks are not logged and disappear when the conversation is
closed or its scrollback cleared.

### Coexistence with built-in XMPP

The plugin id (`prpl-xmpp2`) and file name (`libxmpp2.so`) differ from the
built-in plugin (`prpl-jabber`), so both can be installed and enabled together.
Accounts, buddy lists, and logs are separate per protocol. Use one protocol per
XMPP account at a time.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please also read the
[code of conduct](CODE_OF_CONDUCT.md), [security policy](SECURITY.md), and
[support notes](SUPPORT.md).

## License

GPL-2.0-or-later. See [LICENSE](LICENSE). The code is derived from Pidgin's
libpurple jabber plugin, copyright its respective authors. Pidgin and libpurple
are projects of the Pidgin developers; purple-xmpp2 is not affiliated with them.
