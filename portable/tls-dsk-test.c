/* The TLS handshake inside SIP (TLS-DSK) against OpenSSL as the server, in memory. GPLv2+. */
#include <glib.h>
#include <string.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/provider.h>
#include <openssl/ssl.h>
#include "sipe-cert-crypto.h"
#include "sipe-common.h"
#include "sipe-crypt.h"
#include "sipe-digest.h"
#include "sipe-tls.h"
#include "sip-sec.h"
#include "sip-sec-mech.h"
#include "sip-sec-tls-dsk.h"
#include "csipe.h"

static X509 *cert;
static EVP_PKEY *key;
static struct sipe_cert_crypto *crypto;

static int any_client(int ok, X509_STORE_CTX *ctx)
{
	(void) ok; (void) ctx;
	return 1;
}

static void make_certificate(void)
{
	key = EVP_RSA_gen(2048);
	cert = X509_new();
	g_assert_true(key && cert);
	X509_set_version(cert, 2);
	ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
	X509_gmtime_adj(X509_getm_notBefore(cert), 0);
	X509_gmtime_adj(X509_getm_notAfter(cert), 3600);
	X509_NAME_add_entry_by_txt(X509_get_subject_name(cert), "CN", MBSTRING_ASC, (const guchar *) "pool", -1, -1, 0);
	X509_set_issuer_name(cert, X509_get_subject_name(cert));
	X509_set_pubkey(cert, key);
	g_assert_true(X509_sign(cert, key, EVP_sha256()) > 0);
}

/* What the server allows and what must come of it; no suite: the sign-in is refused. */
struct server {
	const char *name;
	int min, max;
	const char *ciphers;
	const char *signatures;	/* of the client, NULL: any */
	gboolean strict;	/* no SHA-1 suites and one record for the whole answer, as SChannel sends it */
	int version;
	const char *suite;
	enum sipe_tls_digest_algorithm algorithm;
};

/* Several handshake records become one. */
static GByteArray *merge(const guchar *data, gsize length)
{
	GByteArray *body = g_byte_array_new();
	guchar head[5];
	memcpy(head, data, 5);
	while (length >= 5 && data[0] == 22) {
		gsize part = data[3] << 8 | data[4];
		g_byte_array_append(body, data + 5, part);
		data += 5 + part;
		length -= 5 + part;
	}
	g_assert_cmpuint(length, ==, 0);
	head[3] = body->len >> 8;
	head[4] = body->len & 0xFF;
	g_byte_array_prepend(body, head, 5);
	return body;
}

static void handshake(gconstpointer data)
{
	const struct server *s = data;
	SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
	g_assert_true(SSL_CTX_use_certificate(ctx, cert) && SSL_CTX_use_PrivateKey(ctx, key));
	SSL_CTX_set_security_level(ctx, 0);
	SSL_CTX_set_min_proto_version(ctx, s->min);
	SSL_CTX_set_max_proto_version(ctx, s->max);
	g_assert_true(SSL_CTX_set_cipher_list(ctx, s->ciphers));
	SSL_CTX_set_options(ctx, SSL_OP_CIPHER_SERVER_PREFERENCE);
	SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, any_client);
	if (s->signatures) g_assert_true(SSL_CTX_set1_client_sigalgs_list(ctx, s->signatures));
	SSL *ssl = SSL_new(ctx);
	BIO *in = BIO_new(BIO_s_mem()), *out = BIO_new(BIO_s_mem());
	SSL_set_bio(ssl, in, out);

	gpointer certificate = sipe_cert_crypto_test_certificate(crypto);
	SipSecContext sec = sip_sec_create_context__tls_dsk(0);
	g_assert_true(sec->acquire_cred_func(sec, NULL, certificate));
	SipSecBuffer from = { 0, NULL }, to = { 0, NULL };
	gboolean ok = FALSE;
	for (int turn = 0; turn < 4; turn++) {
		to.value = NULL;
		to.length = 0;
		ok = sec->init_context_func(sec, from, &to, NULL);
		g_free(from.value);
		from.value = NULL;
		if (!ok || (sec->flags & SIP_SEC_FLAG_COMMON_READY)) break;
		if (turn == 0) {
			/* the hello offers TLS 1.2 and no export cipher */
			g_assert_cmpint(to.value[9] << 8 | to.value[10], ==, TLS1_2_VERSION);
		}
		g_assert_cmpint(BIO_write(in, to.value, to.length), ==, to.length);
		g_free(to.value);
		SSL_accept(ssl);
		char *answer;
		long length = BIO_get_mem_data(out, &answer);
		if (g_test_verbose()) ERR_print_errors_fp(stderr);
		ERR_clear_error();
		if (s->strict && turn == 0 && answer[0] == 22) {
			GByteArray *one = merge((guchar *) answer, length);
			from.length = one->len;
			from.value = g_byte_array_free(one, FALSE);
		} else {
			from.length = length;
			from.value = g_memdup2(answer, length);
		}
		(void) BIO_reset(out);
	}

	if (!s->suite) {
		g_assert_false(ok);
		g_assert_false(SSL_is_init_finished(ssl));
	} else {
		g_assert_true(ok && (sec->flags & SIP_SEC_FLAG_COMMON_READY));
		g_assert_true(SSL_is_init_finished(ssl));	/* it checked our signature and Finished */
		g_assert_cmpint(SSL_version(ssl), ==, s->version);
		g_assert_cmpstr(SSL_get_cipher_name(ssl), ==, s->suite);
		/* The keys that sign SIP: [MS-SIPAE] 3.2.5.1, computed by OpenSSL. */
		guchar keys[128], expected[EVP_MAX_MD_SIZE];
		unsigned int length;
		g_assert_cmpint(SSL_export_keying_material(ssl, keys, sizeof keys, "client EAP encryption", 21, NULL, 0, 0), ==, 1);
		const EVP_MD *md = s->algorithm == SIPE_TLS_DIGEST_ALGORITHM_SHA256 ? EVP_sha256() :
			s->algorithm == SIPE_TLS_DIGEST_ALGORITHM_SHA1 ? EVP_sha1() : EVP_md5();
		SipSecBuffer mine = { 0, NULL };
		g_assert_true(sec->make_signature_func(sec, "<TLS-DSK>", &mine));
		HMAC(md, keys + 64, 32, (const guchar *) "<TLS-DSK>", 9, expected, &length);
		g_assert_cmpmem(mine.value, mine.length, expected, length);
		g_free(mine.value);
		HMAC(md, keys + 96, 32, (const guchar *) "<200 OK>", 8, expected, &length);
		SipSecBuffer theirs = { length, expected };
		g_assert_true(sec->verify_signature_func(sec, "<200 OK>", theirs));
		theirs.length = 4;	/* a short one is not a match */
		g_assert_false(sec->verify_signature_func(sec, "<200 OK>", theirs));
		theirs.length = length;
		expected[length - 1] ^= 1;
		g_assert_false(sec->verify_signature_func(sec, "<200 OK>", theirs));
	}
	sec->destroy_context_func(sec);
	sipe_cert_crypto_destroy(certificate);
	SSL_free(ssl);
	SSL_CTX_free(ctx);
}

/* A server may send anything: nothing outside the message is read (run with a sanitizer). */
static void garbage(void)
{
	gpointer certificate = sipe_cert_crypto_test_certificate(crypto);
	GRand *random = g_rand_new_with_seed(1);
	static const guchar hello[] = { 22, 3, 3, 0, 0, 2, 0, 0, 0, 3, 3 };
	for (int i = 0; i < 20000; i++) {
		struct sipe_tls_state *state = sipe_tls_start(certificate);
		g_assert_true(sipe_tls_next(state));
		g_free(state->out_buffer);
		state->out_buffer = NULL;
		gsize length = g_rand_int_range(random, 1, 120);
		guchar *in = g_malloc(length);
		for (gsize n = 0; n < length; n++) in[n] = g_rand_int(random);
		memcpy(in, hello, MIN(length, sizeof hello));
		if (length > 9) {
			in[4] = length - 5;
			in[5] = g_rand_boolean(random) ? 2 : g_rand_boolean(random) ? 11 : 13;
			in[8] = length - 9 + (g_rand_int_range(random, 0, 4) ? 0 : 3);
		}
		state->in_buffer = in;
		state->in_length = length;
		g_assert_false(sipe_tls_next(state));
		sipe_tls_free(state);
		g_free(in);
	}
	g_rand_free(random);
	sipe_cert_crypto_destroy(certificate);
}

static void random_bytes(void)
{
	/* the same start of the program does not give the same keys */
	struct sipe_tls_random one, two;
	srand(1);
	sipe_tls_fill_random(&one, 256);
	srand(1);
	sipe_tls_fill_random(&two, 256);
	g_assert_cmpuint(one.length, ==, 32);
	g_assert_true(memcmp(one.buffer, two.buffer, 32));
	sipe_tls_free_random(&one);
	sipe_tls_free_random(&two);
}

int main(int argc, char **argv)
{
	/* What Microsoft leaves on after TLS 1.0 and 1.1 are switched off, but for ECDHE. */
#define MICROSOFT "ECDHE-RSA-AES256-GCM-SHA384:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA256:AES128-SHA256"
	static const struct server servers[] = {
		{ "tls12-only", TLS1_2_VERSION, TLS1_2_VERSION, MICROSOFT, NULL, FALSE, TLS1_2_VERSION, "AES256-SHA256", SIPE_TLS_DIGEST_ALGORITHM_SHA256 },
		{ "tls12-one-record", TLS1_2_VERSION, TLS1_2_VERSION, MICROSOFT, NULL, TRUE, TLS1_2_VERSION, "AES256-SHA256", SIPE_TLS_DIGEST_ALGORITHM_SHA256 },
		{ "tls12-aes128", TLS1_2_VERSION, TLS1_2_VERSION, "AES128-SHA256", NULL, FALSE, TLS1_2_VERSION, "AES128-SHA256", SIPE_TLS_DIGEST_ALGORITHM_SHA256 },
		{ "tls12-sha1-suite", TLS1_2_VERSION, TLS1_2_VERSION, "AES256-SHA", NULL, TRUE, TLS1_2_VERSION, "AES256-SHA", SIPE_TLS_DIGEST_ALGORITHM_SHA1 },
		{ "tls12-sha1-signature", TLS1_2_VERSION, TLS1_2_VERSION, "AES256-SHA256", "RSA+SHA1", FALSE, TLS1_2_VERSION, "AES256-SHA256", SIPE_TLS_DIGEST_ALGORITHM_SHA256 },
		{ "tls12-no-signature", TLS1_2_VERSION, TLS1_2_VERSION, "AES256-SHA256", "ECDSA+SHA256", FALSE, 0, NULL, SIPE_TLS_DIGEST_ALGORITHM_NONE },
		{ "tls13-allowed", TLS1_VERSION, TLS1_3_VERSION, MICROSOFT, NULL, FALSE, TLS1_2_VERSION, "AES256-SHA256", SIPE_TLS_DIGEST_ALGORITHM_SHA256 },
		{ "tls13-only", TLS1_3_VERSION, TLS1_3_VERSION, MICROSOFT, NULL, FALSE, 0, NULL, SIPE_TLS_DIGEST_ALGORITHM_NONE },
		{ "ecdhe-only", TLS1_2_VERSION, TLS1_2_VERSION, "ECDHE-RSA-AES256-GCM-SHA384", NULL, FALSE, 0, NULL, SIPE_TLS_DIGEST_ALGORITHM_NONE },
		{ "tls11", TLS1_1_VERSION, TLS1_1_VERSION, "AES256-SHA", NULL, FALSE, TLS1_1_VERSION, "AES256-SHA", SIPE_TLS_DIGEST_ALGORITHM_SHA1 },
		{ "tls10-aes128", TLS1_VERSION, TLS1_VERSION, "AES128-SHA", NULL, FALSE, TLS1_VERSION, "AES128-SHA", SIPE_TLS_DIGEST_ALGORITHM_SHA1 },
		{ "tls10-one-record", TLS1_VERSION, TLS1_VERSION, "AES256-SHA", NULL, TRUE, TLS1_VERSION, "AES256-SHA", SIPE_TLS_DIGEST_ALGORITHM_SHA1 },
	};
	g_test_init(&argc, &argv, NULL);
	OSSL_PROVIDER_load(NULL, "default");
	sipe_crypto_init(FALSE);
	crypto = sipe_cert_crypto_init();
	g_assert_nonnull(crypto);
	make_certificate();
	for (gsize i = 0; i < G_N_ELEMENTS(servers); i++) {
		char *path = g_strconcat("/tls-dsk/", servers[i].name, NULL);
		g_test_add_data_func(path, &servers[i], handshake);
		g_free(path);
	}
	g_test_add_func("/tls-dsk/garbage", garbage);
	g_test_add_func("/tls-dsk/random", random_bytes);
	int result = g_test_run();
	sipe_cert_crypto_free(crypto);
	return result;
}
