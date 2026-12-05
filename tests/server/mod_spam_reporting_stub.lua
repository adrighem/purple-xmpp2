-- Test-only: advertise XEP-0377 reporting (urn:xmpp:reporting:1) on the
-- virtual host. Prosody 13 core has no spam reporting module; its blocklist
-- ignores the <report/> child and blocks the JID, which is all XEP-0377 asks
-- of a server that merely accepts reports. Switch off with the profile name
-- "spam_reporting_stub" (run.sh XMPP2_SERVER_PROFILE).
module:add_feature("urn:xmpp:reporting:1");
