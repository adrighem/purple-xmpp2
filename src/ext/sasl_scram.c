/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 purple-xmpp2 contributors
 */
/**
 * @file sasl_scram.c SASL SCRAM mechanisms (libpurple glue)
 *
 * Replaces the inherited auth_scram.c: SCRAM-SHA-256-PLUS,
 * SCRAM-SHA-1-PLUS, SCRAM-SHA-256 and SCRAM-SHA-1 (preferred in that
 * order, all above PLAIN), protocol in core/scram.c, tls-server-end-point
 * channel binding (RFC 5929) in core/certbind.c.  ARCHITECTURE 7.22.
 *
 * auth.c picks the highest-priority mechanism the server lists; all four
 * share scram_start(), which then makes the real choice with what auth.c
 * does not know: whether this connection can bind (TLS, peer certificate
 * with a hash we support) and whether the server offers
 * tls-server-end-point (XEP-0440 <sasl-channel-binding/>).  A -PLUS
 * mechanism is used only when both hold; the GS2 flag is "y" when we could
 * bind but the server lists no -PLUS mechanism at all (RFC 5802 6: a
 * server that supports binding then fails the exchange, which detects a
 * stripped -PLUS), else "n".
 */
#include "xmpp2_internal.h"

#include <glib/gstdio.h>
#include <unistd.h>

#include "certificate.h"
#include "debug.h"
#include "sslconn.h"

#include "auth.h"
#include "core/certbind.h"
#include "core/scram.h"
#include "jutil.h"
#include "namespaces.h"

#define X2_DBG "xmpp2-sasl"
#define NS_SASL_CB "urn:xmpp:sasl-cb:0"
#define CB_TYPE "tls-server-end-point"

typedef struct {
	X2Scram *scram;
	gboolean final_sent;    /* client-final went out */
} ScramState;

static JabberSaslState scram_start(JabberStream *js, xmlnode *mechanisms,
                                   xmlnode **reply, char **error);
static JabberSaslState scram_challenge(JabberStream *js, xmlnode *packet,
                                       xmlnode **reply, char **error);
static JabberSaslState scram_success(JabberStream *js, xmlnode *packet,
                                     char **error);
static void scram_dispose(JabberStream *js);

#define MECH(prio, name) \
	{ prio, name, scram_start, scram_challenge, scram_success, NULL, \
	  scram_dispose }

/* Preference order; auth.c sorts by the priority field. */
static JabberSaslMech mechs[] = {
	MECH(53, "SCRAM-SHA-256-PLUS"),
	MECH(52, "SCRAM-SHA-1-PLUS"),
	MECH(51, "SCRAM-SHA-256"),
	MECH(50, "SCRAM-SHA-1"),
};
static const X2ScramHash mech_hash[] = {
	X2_SCRAM_SHA256, X2_SCRAM_SHA1, X2_SCRAM_SHA256, X2_SCRAM_SHA1
};
static const gboolean mech_plus[] = { TRUE, TRUE, FALSE, FALSE };

JabberSaslMech **
jabber_auth_get_scram_mechs(gint *count)
{
	static JabberSaslMech *list[G_N_ELEMENTS(mechs)];
	gsize i;

	for (i = 0; i < G_N_ELEMENTS(mechs); i++)
		list[i] = &mechs[i];
	*count = G_N_ELEMENTS(list);
	return list;
}

static gboolean
offered(xmlnode *mechanisms, const char *name)
{
	xmlnode *m;
	gboolean found = FALSE;

	for (m = xmlnode_get_child(mechanisms, "mechanism"); m && !found;
	     m = xmlnode_get_next_twin(m)) {
		char *data = xmlnode_get_data(m);

		found = purple_strequal(data, name);
		g_free(data);
	}
	return found;
}

static gboolean
offers_any_plus(xmlnode *mechanisms)
{
	xmlnode *m;
	gboolean found = FALSE;

	for (m = xmlnode_get_child(mechanisms, "mechanism"); m && !found;
	     m = xmlnode_get_next_twin(m)) {
		char *data = xmlnode_get_data(m);

		found = data != NULL && g_str_has_suffix(data, "-PLUS");
		g_free(data);
	}
	return found;
}

/* XEP-0440: the <stream:features/> holding <mechanisms/> lists the types. */
static gboolean
offers_cb_type(xmlnode *mechanisms, const char *type)
{
	xmlnode *cb, *t;

	if (mechanisms->parent == NULL)
		return FALSE;
	cb = xmlnode_get_child_with_namespace(mechanisms->parent,
	                                      "sasl-channel-binding",
	                                      NS_SASL_CB);
	for (t = cb ? xmlnode_get_child(cb, "channel-binding") : NULL; t;
	     t = xmlnode_get_next_twin(t))
		if (purple_strequal(xmlnode_get_attrib(t, "type"), type))
			return TRUE;
	return FALSE;
}

/*
 * The server certificate in DER.  libpurple 2 has no DER accessor; the
 * certificate scheme exports PEM to a file, so it goes through a private
 * temporary directory (a public certificate, nothing secret).
 */
static guint8 *
peer_cert_der(PurpleCertificate *crt, gsize *len)
{
	char *dir, *path, *save, *pem = NULL;
	guint8 *der = NULL;

	*len = 0;
	dir = g_dir_make_tmp("xmpp2-cb-XXXXXX", NULL);
	if (dir == NULL)
		return NULL;
	path = g_build_filename(dir, "peer.pem", NULL);
	save = g_strconcat(path, ".save", NULL);
	if (purple_certificate_export(path, crt))
		g_file_get_contents(path, &pem, NULL, NULL);
	g_unlink(path);
	g_unlink(save);
	g_rmdir(dir);
	if (pem != NULL)
		der = x2_cb_pem_to_der(pem, len);
	g_free(pem);
	g_free(save);
	g_free(path);
	g_free(dir);
	return der;
}

/*
 * tls-server-end-point for this connection, or FALSE (no TLS, no
 * certificate, unsupported signature hash, or the exported certificate is
 * not the one libpurple verified).
 */
static gboolean
connection_binding(JabberStream *js, guint8 **out, gsize *out_len)
{
	GList *certs;
	GByteArray *fp;
	guint8 *der, digest[32];
	gsize der_len = 0, n = sizeof(digest);
	gboolean ok = FALSE;
	GChecksum *c;

	*out = NULL;
	*out_len = 0;
	if (js->gsc == NULL)
		return FALSE;
	certs = purple_ssl_get_peer_certificates(js->gsc);
	if (certs == NULL) {
		purple_debug_info(X2_DBG, "no peer certificate for channel "
		                  "binding\n");
		return FALSE;
	}
	der = peer_cert_der(certs->data, &der_len);
	fp = purple_certificate_get_fingerprint_sha256(certs->data, FALSE);
	purple_certificate_destroy_list(certs);
	if (der == NULL || fp == NULL || fp->len != sizeof(digest)) {
		purple_debug_info(X2_DBG, "no peer certificate for channel "
		                  "binding\n");
		goto out;
	}
	c = g_checksum_new(G_CHECKSUM_SHA256);
	g_checksum_update(c, der, (gssize)der_len);
	g_checksum_get_digest(c, digest, &n);
	g_checksum_free(c);
	if (memcmp(digest, fp->data, sizeof(digest)) != 0) {
		purple_debug_error(X2_DBG, "exported certificate does not match "
		                   "the verified one; no channel binding\n");
		goto out;
	}
	ok = x2_cb_tls_server_end_point(der, der_len, out, out_len);
	if (!ok)
		purple_debug_info(X2_DBG, "certificate signature hash not "
		                  "usable for " CB_TYPE "\n");
out:
	if (fp != NULL)
		g_byte_array_free(fp, TRUE);
	g_free(der);
	return ok;
}

/* 24 bytes from the system CSPRNG, base64: 32 printable characters. */
static char *
make_cnonce(void)
{
	guint8 b[24];
	char *s;

	if (getentropy(b, sizeof(b)) != 0)
		return NULL;
	s = g_base64_encode(b, sizeof(b));
	x2_scram_wipe(b, sizeof(b));
	return s;
}

static xmlnode *
sasl_node(const char *name, const char *text)
{
	xmlnode *n = xmlnode_new(name);

	xmlnode_set_namespace(n, NS_XMPP_SASL);
	if (text != NULL && *text != '\0') {
		char *enc = g_base64_encode((const guchar *)text, strlen(text));

		xmlnode_insert_data(n, enc, -1);
		g_free(enc);
	}
	return n;
}

/* Base64 payload of a SASL element as a C string; NULL if empty or
 * holding NUL bytes (SCRAM messages never do). */
static char *
payload(xmlnode *packet)
{
	char *enc = xmlnode_get_data(packet), *out;
	guchar *dec;
	gsize len = 0;

	if (enc == NULL || *enc == '\0') {
		g_free(enc);
		return NULL;
	}
	dec = g_base64_decode(enc, &len);
	g_free(enc);
	if (dec == NULL || len == 0 || memchr(dec, '\0', len) != NULL) {
		g_free(dec);
		return NULL;
	}
	out = g_strndup((const char *)dec, len);
	g_free(dec);
	return out;
}

static JabberSaslState
scram_start(JabberStream *js, xmlnode *mechanisms, xmlnode **reply,
            char **error)
{
	guint8 *cb = NULL;
	gsize cb_len = 0, i;
	gboolean can_bind, tsep;
	X2ScramCb flag;
	char *user, *pass, *cnonce, *first;
	ScramState *st;

	can_bind = jabber_stream_is_ssl(js) &&
	           connection_binding(js, &cb, &cb_len);
	tsep = offers_cb_type(mechanisms, CB_TYPE);
	purple_debug_misc(X2_DBG, "can bind: %s, server offers " CB_TYPE
	                  ": %s\n", can_bind ? "yes" : "no",
	                  tsep ? "yes" : "no");

	for (i = 0; i < G_N_ELEMENTS(mechs); i++) {
		if (!offered(mechanisms, mechs[i].name))
			continue;
		if (mech_plus[i] && !(can_bind && tsep))
			continue;
		break;
	}
	if (i == G_N_ELEMENTS(mechs)) {
		/* only -PLUS offered and we cannot bind: next best is PLAIN */
		g_free(cb);
		if (offered(mechanisms, "PLAIN")) {
			purple_debug_info(X2_DBG, "SCRAM unusable, PLAIN\n");
			js->auth_mech = jabber_auth_get_plain_mech();
			return js->auth_mech->start(js, mechanisms, reply, error);
		}
		*error = g_strdup(_("Server does not use any supported "
		                    "authentication method"));
		return JABBER_SASL_STATE_FAIL;
	}

	if (mech_plus[i])
		flag = X2_SCRAM_CB_USED;
	else if (can_bind && !offers_any_plus(mechanisms))
		flag = X2_SCRAM_CB_NOT_OFFERED;
	else
		flag = X2_SCRAM_CB_NONE;
	purple_debug_info(X2_DBG, "mechanism %s, gs2 %s\n", mechs[i].name,
	                  flag == X2_SCRAM_CB_USED ? "p=" CB_TYPE
	                  : flag == X2_SCRAM_CB_NOT_OFFERED ? "y" : "n");

	user = jabber_saslprep(js->user->node);
	pass = jabber_saslprep(purple_connection_get_password(js->gc));
	cnonce = make_cnonce();
	if (user == NULL || pass == NULL || cnonce == NULL) {
		*error = g_strdup(user == NULL
			? _("Unable to canonicalize username")
			: pass == NULL ? _("Unable to canonicalize password")
			: _("No random numbers available"));
		g_free(user);
		if (pass != NULL)
			x2_scram_wipe(pass, strlen(pass));
		g_free(pass);
		g_free(cnonce);
		g_free(cb);
		return JABBER_SASL_STATE_FAIL;
	}

	st = g_new0(ScramState, 1);
	st->scram = x2_scram_new(mech_hash[i], user, pass, cnonce, flag,
	                         flag == X2_SCRAM_CB_USED ? CB_TYPE : NULL,
	                         flag == X2_SCRAM_CB_USED ? cb : NULL,
	                         flag == X2_SCRAM_CB_USED ? cb_len : 0);
	x2_scram_wipe(pass, strlen(pass));
	g_free(pass);
	g_free(user);
	g_free(cnonce);
	g_free(cb);
	if (st->scram == NULL) {
		g_free(st);
		*error = g_strdup(_("Unable to canonicalize username"));
		return JABBER_SASL_STATE_FAIL;
	}
	js->auth_mech = &mechs[i];
	js->auth_mech_data = st;

	first = x2_scram_client_first(st->scram);
	*reply = sasl_node("auth", first);
	xmlnode_set_attrib(*reply, "mechanism", mechs[i].name);
	g_free(first);
	return JABBER_SASL_STATE_CONTINUE;
}

/* auth.c raises the connection error and drops the stream; it never
 * sends (or frees) a reply on failure, so none is built. */
static JabberSaslState
fail(char **error, const char *msg)
{
	*error = g_strdup(msg);
	return JABBER_SASL_STATE_FAIL;
}

static gboolean
verify(ScramState *st, const char *in, char **error)
{
	X2ScramError err = X2_SCRAM_OK;
	char *server_error = NULL;

	if (x2_scram_verify_server_final(st->scram, in, &err, &server_error)) {
		purple_debug_info(X2_DBG, "server signature verified\n");
		return TRUE;
	}
	purple_debug_error(X2_DBG, "server-final rejected: %s%s%s\n",
	                   x2_scram_strerror(err),
	                   server_error ? ": " : "",
	                   server_error ? server_error : "");
	g_free(server_error);
	*error = g_strdup(err == X2_SCRAM_ERR_SERVER
		? _("Authentication failed")
		: _("The server could not prove that it knows your password"));
	return FALSE;
}

static JabberSaslState
scram_challenge(JabberStream *js, xmlnode *packet, xmlnode **reply,
                char **error)
{
	ScramState *st = js->auth_mech_data;
	X2ScramError err = X2_SCRAM_OK;
	char *in, *out;

	if (st == NULL)
		return fail(error, _("Unexpected response from server"));
	in = payload(packet);
	if (in == NULL)
		return fail(error, _("Invalid challenge from server"));

	if (!st->final_sent) {
		out = x2_scram_client_final(st->scram, in, &err);
		g_free(in);
		if (out == NULL) {
			purple_debug_error(X2_DBG, "server-first rejected: %s\n",
			                   x2_scram_strerror(err));
			return fail(error, _("Invalid challenge from server"));
		}
		st->final_sent = TRUE;
		*reply = sasl_node("response", out);
		x2_scram_wipe(out, strlen(out));
		g_free(out);
		return JABBER_SASL_STATE_CONTINUE;
	}

	/* The verifier as a challenge: check it, answer empty. */
	if (x2_scram_verified(st->scram) || !verify(st, in, error)) {
		g_free(in);
		if (*error == NULL)
			*error = g_strdup(_("Unexpected response from server"));
		return JABBER_SASL_STATE_FAIL;
	}
	g_free(in);
	*reply = sasl_node("response", NULL);
	return JABBER_SASL_STATE_CONTINUE;
}

static JabberSaslState
scram_success(JabberStream *js, xmlnode *packet, char **error)
{
	ScramState *st = js->auth_mech_data;
	char *enc, *in;
	gboolean has_data;

	if (st == NULL || !st->final_sent) {
		*error = g_strdup(_("Unexpected response from server"));
		return JABBER_SASL_STATE_FAIL;
	}
	enc = xmlnode_get_data(packet);
	has_data = enc != NULL && *enc != '\0';
	g_free(enc);

	if (!has_data) {
		/* Never accept a success the server did not sign. */
		if (x2_scram_verified(st->scram))
			return JABBER_SASL_STATE_OK;
		*error = g_strdup(_("The server could not prove that it knows "
		                    "your password"));
		return JABBER_SASL_STATE_FAIL;
	}
	if (x2_scram_verified(st->scram)) {
		/* verifier came as a challenge and is repeated: already checked */
		purple_debug_info(X2_DBG, "ignoring data on <success/>, server "
		                  "signature was verified before\n");
		return JABBER_SASL_STATE_OK;
	}
	in = payload(packet);
	if (in == NULL) {
		*error = g_strdup(_("Invalid response from server"));
		return JABBER_SASL_STATE_FAIL;
	}
	if (!verify(st, in, error)) {
		g_free(in);
		return JABBER_SASL_STATE_FAIL;
	}
	g_free(in);
	return JABBER_SASL_STATE_OK;
}

static void
scram_dispose(JabberStream *js)
{
	ScramState *st = js->auth_mech_data;

	if (st == NULL)
		return;
	x2_scram_free(st->scram);
	g_free(st);
	js->auth_mech_data = NULL;
}
