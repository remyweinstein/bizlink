/* An RDP server for the tests of the viewer (sfb-rdp.c): it draws a known
 * picture and a pointer. GPLv2+. */
#pragma once
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

#include <freerdp/codec/nsc.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/channels/wtsvc.h>
#include <freerdp/freerdp.h>
#include <freerdp/input.h>
#include <freerdp/peer.h>
#include <winpr/synch.h>

#define MAX_W 1000
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static volatile gint W = 1000, H = 600, resize;   /* the shared window */
static volatile gint small;   /* as the server of a meeting does before the picture: 32x32, nothing drawn */
static gboolean draw_small;
static volatile gint close_server;
static gboolean encrypted;

/* ---- who may control the screen ([MS-RDPEMC]) ---- */

#define ME 7u   /* the viewer, as the server calls it */
enum { TELL_NOTHING, TELL_VIEW, TELL_REFUSE, TELL_CONTROL, TELL_GONE, TELL_RUBBISH, TELL_PENDING, TELL_DECLINED };
static volatile gint to_tell;          /* the server says it to the viewer */
static gboolean grant_at_once;      /* tells of the viewer by itself, and lets it when asked */
static GMutex heard_lock;
static GString *heard;              /* what the viewer has asked for and done */

static void hear(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	g_mutex_lock(&heard_lock);
	if (!heard) heard = g_string_new("");
	g_string_append_vprintf(heard, fmt, ap);
	g_string_append_c(heard, ' ');
	g_mutex_unlock(&heard_lock);
	va_end(ap);
}

static void put(GByteArray *to, guint32 value, int bytes)
{
	for (int i = 0; i < bytes; i++) g_byte_array_append(to, &(guint8) { (guint8) (value >> (8 * i)) }, 1);
}

static void put_participant(GByteArray *to, guint32 id, guint flags, guint name)
{
	put(to, 8, 2); put(to, 4 + 12 + name * 2, 2);
	put(to, id, 4); put(to, 0, 4); put(to, flags, 2);
	put(to, name, 2);
	for (guint i = 0; i < name; i++) put(to, 'A', 2);
}

static void server_tell(freerdp_peer *p, int what)
{
	GByteArray *m = g_byte_array_new();
	switch (what) {
	case TELL_VIEW:
		put(m, 1, 2); put(m, 5, 2); put(m, 0, 1);            /* a filter: of no use */
		put_participant(m, 3, 3, 4);                         /* somebody else, who controls */
		put_participant(m, ME, 1 | 4, 5);
		put(m, 0x77, 2); put(m, 6, 2); put(m, 0, 2);         /* not known */
		break;
	case TELL_REFUSE: put(m, 13, 2); put(m, 14, 2); put(m, 3, 2); put(m, ME, 4); put(m, 1, 4); break;
	case TELL_CONTROL: put_participant(m, ME, 1 | 2, 3000); break;   /* in several parts */
	case TELL_PENDING:   /* as SfB does it: the request is taken, the person is asked */
		put(m, 13, 2); put(m, 14, 2); put(m, 0, 2); put(m, ME, 4); put(m, 0, 4);
		put_participant(m, ME, 0, 0);
		break;
	case TELL_DECLINED: put_participant(m, ME, 1 | 8, 0); break;
	case TELL_GONE: put(m, 7, 2); put(m, 16, 2); put(m, ME, 4); put(m, 0, 4); put(m, 0, 4); break;
	case TELL_RUBBISH: put(m, 8, 2); put(m, 0xfff0, 2); put(m, ME, 4); break;
	default: break;
	}
	UINT16 channel = WTSChannelGetId(p, "encomsp");
	CHECK(channel);
	CHECK(p->SendChannelData(p, channel, m->data, m->len));
	if (what == TELL_RUBBISH) {
		static const guint8 bad[][6] = { { 8, 0, 6, 0, 7, 0 }, { 13, 0, 5, 0, 1, 0 }, { 7, 0, 2, 0, 0, 0 }, { 8 } };
		for (guint i = 0; i < G_N_ELEMENTS(bad); i++) CHECK(p->SendChannelData(p, channel, bad[i], i == 3 ? 1 : 6));
	}
	g_byte_array_unref(m);
}

static BOOL server_channel(freerdp_peer *p, UINT16 channel, const BYTE *d, size_t len, UINT32 flags, size_t total)
{
	CHECK(channel == WTSChannelGetId(p, "encomsp"));
	CHECK(len == 10 && total == 10 && (flags & 3) == 3);
	CHECK(d[0] == 9 && d[1] == 0 && d[2] == 10 && d[3] == 0 && d[5] == 0);
	CHECK(d[6] == ME && !d[7] && !d[8] && !d[9]);
	hear("ask%u", d[4]);
	if (grant_at_once && d[4] == 3) g_atomic_int_set(&to_tell, TELL_CONTROL);
	return TRUE;
}

static BOOL server_mouse(rdpInput *input, UINT16 flags, UINT16 x, UINT16 y)
{
	(void) input;
	hear("m%x@%u,%u", flags, x, y);
	return TRUE;
}

static BOOL server_key_event(rdpInput *input, UINT16 flags, UINT8 code)
{
	(void) input;
	hear("k%x%s%s%s", code, flags & KBD_FLAGS_EXTENDED ? "x" : "", flags & KBD_FLAGS_DOWN ? "=" : "",
	     flags & KBD_FLAGS_RELEASE ? "-" : "+");
	return TRUE;
}

static void server_key(rdpSettings *s)
{
	EVP_PKEY *pkey = EVP_RSA_gen(2048);
	X509 *x = X509_new();
	CHECK(pkey && x);
	X509_set_version(x, 2);
	ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
	X509_gmtime_adj(X509_getm_notBefore(x), 0);
	X509_gmtime_adj(X509_getm_notAfter(x), 3600);
	X509_set_pubkey(x, pkey);
	/* its type is a macro in the headers of Windows */
	CHECK(X509_NAME_add_entry_by_txt(X509_get_subject_name(x), "CN", MBSTRING_ASC, (const guchar *) "test", -1, -1, 0));
	X509_set_issuer_name(x, X509_get_subject_name(x));
	CHECK(X509_sign(x, pkey, EVP_sha256()));
	char *text;
	BIO *b = BIO_new(BIO_s_mem());
	PEM_write_bio_PrivateKey_traditional(b, pkey, NULL, NULL, 0, NULL, NULL);
	BIO_write(b, "", 1);
	BIO_get_mem_data(b, &text);
	rdpPrivateKey *key = freerdp_key_new_from_pem(text);
	BIO_free(b);
	b = BIO_new(BIO_s_mem());
	PEM_write_bio_X509(b, x);
	BIO_write(b, "", 1);
	BIO_get_mem_data(b, &text);
	rdpCertificate *cert = freerdp_certificate_new_from_pem(text);
	BIO_free(b);
	X509_free(x);
	EVP_PKEY_free(pkey);
	CHECK(key && cert);
	CHECK(freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerRsaKey, key, 1));
	CHECK(freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerCertificate, cert, 1));
}

static BOOL server_post_connect(freerdp_peer *p)
{
	rdpSettings *s = p->context->settings;
	/* the viewer is told nothing useful about this computer */
	CHECK(!strcmp(freerdp_settings_get_string(s, FreeRDP_ClientHostname), "BizLink"));
	CHECK(freerdp_settings_get_uint32(s, FreeRDP_ChannelCount) == 1);   /* that of the control */
	CHECK(WTSChannelGetId(p, "encomsp"));
	return TRUE;
}

static volatile gint activated;
static BOOL server_activate(freerdp_peer *p)
{
	(void) p;
	g_atomic_int_set(&activated, 1);
	return TRUE;
}

/* left half red, right half blue, then a green pointer at 100,200 */
static void server_draw(freerdp_peer *p)
{
	rdpContext *c = p->context;
	rdpUpdate *u = c->update;
	NSC_CONTEXT *nsc = nsc_context_new();
	CHECK(nsc && nsc_context_set_parameters(nsc, NSC_COLOR_FORMAT, PIXEL_FORMAT_BGRX32));
	static guint8 px[MAX_W * 100 * 4];
	for (int i = 0; i < W * 100; i++) {
		gboolean left = i % W < W / 2;
		px[i * 4] = left ? 0 : 255; px[i * 4 + 1] = 0; px[i * 4 + 2] = left ? 255 : 0; px[i * 4 + 3] = 255;
	}
	for (UINT32 y = 0; y < H; y += 100) {
		wStream *s = Stream_New(NULL, 65536);
		const UINT32 rows = MIN(100, (UINT32) H - y);
		CHECK(nsc_compose_message(nsc, s, px, W, rows, W * 4));
		SURFACE_BITS_COMMAND cmd = { 0 };
		cmd.cmdType = CMDTYPE_SET_SURFACE_BITS;
		cmd.destTop = y; cmd.destRight = W; cmd.destBottom = y + rows;
		cmd.bmp.bpp = 32;
		cmd.bmp.codecID = (UINT16) freerdp_settings_get_uint32(c->settings, FreeRDP_NSCodecId);
		cmd.bmp.width = W; cmd.bmp.height = (UINT16) rows;
		cmd.bmp.bitmapDataLength = (UINT32) Stream_GetPosition(s);
		cmd.bmp.bitmapData = Stream_Buffer(s);
		CHECK(u->SurfaceBits(c, &cmd));
		Stream_Free(s, TRUE);
	}
	nsc_context_free(nsc);

	static BYTE xor[32 * 32 * 4], and[32 * 4];
	for (int i = 0; i < 32 * 32; i++) { xor[i * 4 + 1] = 255; xor[i * 4 + 3] = 255; }
	POINTER_NEW_UPDATE n = { 0 };
	n.xorBpp = 32;
	n.colorPtrAttr.width = n.colorPtrAttr.height = 32;
	n.colorPtrAttr.hotSpotX = 4; n.colorPtrAttr.hotSpotY = 6;
	n.colorPtrAttr.lengthXorMask = sizeof xor; n.colorPtrAttr.xorMaskData = xor;
	n.colorPtrAttr.lengthAndMask = sizeof and; n.colorPtrAttr.andMaskData = and;
	CHECK(u->pointer->PointerNew(c, &n));
	POINTER_POSITION_UPDATE at = { .xPos = 100, .yPos = 200 };
	CHECK(u->pointer->PointerPosition(c, &at));
}

/* the viewer is activated anew, then the picture is drawn */
static void server_size(freerdp_peer *p)
{
	CHECK(freerdp_settings_set_uint32(p->context->settings, FreeRDP_DesktopWidth, (UINT32) W));
	CHECK(freerdp_settings_set_uint32(p->context->settings, FreeRDP_DesktopHeight, (UINT32) H));
	CHECK(p->context->update->DesktopResize(p->context));
}

static gpointer server_main(gpointer data)
{
	freerdp_peer *p = freerdp_peer_new(GPOINTER_TO_INT(data));
	CHECK(p);
	CHECK(freerdp_peer_context_new(p));
	rdpSettings *s = p->context->settings;
	p->local = !encrypted;   /* FreeRDP leaves out the encryption for local ones */
	server_key(s);
	CHECK(freerdp_settings_set_bool(s, FreeRDP_RdpSecurity, TRUE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_TlsSecurity, FALSE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_NlaSecurity, FALSE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_ExtSecurity, FALSE));
	/* not announced by the viewer, but this server would use them all the same */
	CHECK(freerdp_settings_set_bool(s, FreeRDP_NetworkAutoDetect, FALSE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_SupportMultitransport, FALSE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_SupportHeartbeatPdu, FALSE));
	CHECK(freerdp_settings_set_uint32(s, FreeRDP_EncryptionLevel,
					  encrypted ? ENCRYPTION_LEVEL_CLIENT_COMPATIBLE : ENCRYPTION_LEVEL_NONE));
	CHECK(freerdp_settings_set_bool(s, FreeRDP_NSCodec, TRUE));
	CHECK(freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32));
	CHECK(freerdp_settings_set_uint32(s, FreeRDP_MultifragMaxRequestSize, 0x3EFFFF));
	p->PostConnect = server_post_connect;
	p->Activate = server_activate;
	CHECK(p->Initialize(p));
	p->ReceiveChannelData = server_channel;
	p->context->input->MouseEvent = server_mouse;
	p->context->input->KeyboardEvent = server_key_event;
	gboolean told = FALSE;

	while (!g_atomic_int_get(&close_server)) {
		HANDLE h[32];
		DWORD n = p->GetEventHandles(p, h, 32);
		CHECK(n);
		WaitForMultipleObjects(n, h, FALSE, 50);
		if (!p->CheckFileDescriptor(p)) break;
		const int what = g_atomic_int_get(&to_tell);
		if (what != TELL_NOTHING) {
			server_tell(p, what);
			g_atomic_int_set(&to_tell, TELL_NOTHING);
		}
		if (g_atomic_int_get(&small)) {
			W = H = 32;
			server_size(p);
			g_atomic_int_set(&small, 0);
		} else if (g_atomic_int_compare_and_exchange(&resize, 1, 0)) {
			W = 800; H = 500;
			server_size(p);
		} else if (g_atomic_int_compare_and_exchange(&activated, 1, 0)) {
			/* the size of the screen is the server's, whatever the viewer asked for */
			if (freerdp_settings_get_uint32(s, FreeRDP_DesktopWidth) != (UINT32) W) {
				if (draw_small) {   /* the viewer sees its own size, still empty, for a moment */
					POINTER_SYSTEM_UPDATE none = { .type = SYSPTR_NULL };
					CHECK(p->context->update->pointer->PointerSystem(p->context, &none));
					g_usleep(100000);
				}
				server_size(p);
			}
			else if (W > 32 || draw_small) server_draw(p);
			if (grant_at_once && !told) { told = TRUE; server_tell(p, TELL_VIEW); }
		}
	}
	p->Close(p);        /* says goodbye; a call that just breaks ends with its own BYE */
	p->Disconnect(p);
	freerdp_peer_context_free(p);
	freerdp_peer_free(p);
	return NULL;
}

static gboolean is(const guint8 *px, guint w, guint x, guint y, int b, int g, int r)
{
	const guint8 *p = px + ((gsize) y * w + x) * 4;
	return abs(p[0] - b) < 12 && abs(p[1] - g) < 12 && abs(p[2] - r) < 12;
}

static gboolean picture_right(const guint8 *px, gsize len, guint w, guint h)
{
	if (w != (guint) W || h != (guint) H || len != (gsize) w * h * 4) return FALSE;
	for (gsize i = 3; i < len; i += 4) if (px[i] != 255) return FALSE;   /* opaque */
	return is(px, w, 10, 10, 0, 0, 255) && is(px, w, w - 10, h - 10, 255, 0, 0) &&
	       is(px, w, 96, 194, 0, 255, 0) && is(px, w, 127, 225, 0, 255, 0) &&   /* the pointer, by its hot spot */
	       is(px, w, 95, 194, 0, 0, 255) && is(px, w, 128, 225, 0, 0, 255);
}
