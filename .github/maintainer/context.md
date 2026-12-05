# Maintainer context

## Vision

purple-xmpp2 brings modern XMPP (MAM, carbons, stream resumption, HTTP upload,
receipts, markers, corrections) to Pidgin 2.14 and other libpurple 2 clients,
as a drop-in plugin that coexists with the built-in jabber plugin.

## Priorities

1. Correctness of message delivery and history (no lost, duplicated, or
   misordered messages).
2. Keep the upstream diff against Pidgin 2.14.14 (`89d4711`) small and
   mergeable. See CONTRIBUTING.md.
3. Packaging that just works on Debian, Ubuntu, and Fedora (APT repo, .deb,
   .rpm).
4. Docs stay current: every commit updates the docs it affects.

## Boundaries

- No GTK or Pidgin headers in `src/`; UI lives in `pidgin-plugin/`.
- Dropped on purpose: BOSH, Jingle, Google Talk extensions, Cyrus SASL,
  DIGEST-MD5.
- Never put real JIDs, passwords, or message contents in tests, logs, or
  issues.

## Tone

Concise, direct, friendly. Credit contributors by GitHub username.
