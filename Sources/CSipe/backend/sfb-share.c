/* Our screen for somebody who watches it over RDP. GPLv2+.
 *
 * The mirror of sfb-rdp.c: the one who shares is the RDP server ([MS-SDPEXT]
 * 3.1.5.18). FreeRDP's server side runs on a thread of its own. The picture is
 * compared with what the viewer has, in tiles of 64x64, and what differs is sent:
 * exactly where that is short (text), with RemoteFX where it is not (photos).
 * What cannot be sent yet is not queued: the next round takes the newest picture.
 *
 * The viewer is not trusted: it gets no channel but "encomsp" ([MS-RDPEMC]), and
 * its mouse and keyboard go nowhere until the user has let it.
 */
#ifdef SFB_RDP
#include "sfb-share.h"

#include <string.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

#include <freerdp/channels/wtsvc.h>
#include <freerdp/codec/interleaved.h>
#include <freerdp/codec/planar.h>
#include <freerdp/version.h>
#include <freerdp/codec/rfx.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/freerdp.h>
#include <freerdp/input.h>
#include <freerdp/peer.h>
#include <winpr/synch.h>
#include <winpr/wtsapi.h>

#include "csipe.h"
#include "sfb-pipe.h"
#include "sfb-rdp.h"

#define CONTROL_CHANNEL "encomsp"
/* [MS-CONFAS] 3.2.5.2.1: the group of every participant; their name is their address */
#define GROUP 3766552189u
#define TILE 64
#define MAX_SIDE 8192
#define LONG_TILE 2500        /* bytes: RemoteFX does better than this */
#define ROUND_BYTES 48000     /* then the viewer is listened to again */
#define ROUND_TILES 40        /* the same, for RemoteFX */
#define SOCKET_BUFFER (64 * 1024)
#define FULL_WAIT 10          /* ms, until there may be room again */
#define OFFER_DELAY 150        /* ms: so long after the first messages a real SfB says that one may ask */
#define VIEWER 1u             /* its participant id */

struct sfb_share_picture {
	gint refs;
	GMutex lock;
	guint8 *px;                /* rows of w * 4 */
	guint w, h;
	guint serial;
};

struct sfb_share {
	guint id;
	dispatch_queue_t queue;
	struct sfb_share_callbacks cb;
	void *ctx;
	struct sfb_pipe *pipe;
	struct sfb_share_picture *picture;
	gunichar2 *name;           /* the viewer: the address of the device */
	glong name_len;

	GThread *thread;
	freerdp_peer *peer;
	int peer_fd;
	HANDLE wake;
	volatile gint stopping;
	volatile gint order;       /* from the user: 0, or 1 + allow */

	/* the thread */
	gboolean active, greeted, hidden, shown;
	guint8 *now, *sent;        /* the picture, and what the viewer has of it */
	guint8 *known;             /* a byte for each tile: 0 = the viewer has nothing there */
	guint w, h, cols, rows, serial, next_tile;
	gboolean dirty;
	BITMAP_PLANAR_CONTEXT *planar;
	BITMAP_INTERLEAVED_CONTEXT *interleaved;
	RFX_CONTEXT *rfx;
	guint rfx_w, rfx_h;
	wStream *bits;
	gboolean asked, granted, offered, other_heard;
	gint64 greeted_at;
};

struct share_context {
	rdpContext base;
	struct sfb_share *share;
};

/* queue only: those that were not stopped */
static GHashTable *shares;
static guint next_id = 1;

static void log_text(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void log_text(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	gchar *text = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	sfb_log(text);
	g_free(text);
}

static struct sfb_share *share_of(rdpContext *context)
{
	return ((struct share_context *) context)->share;
}

/* ------------------------------------------------------------------ */
/* the latest picture (any thread)                                     */
/* ------------------------------------------------------------------ */

struct sfb_share_picture *sfb_share_picture_new(void)
{
	struct sfb_share_picture *p = g_new0(struct sfb_share_picture, 1);
	p->refs = 1;
	g_mutex_init(&p->lock);
	return p;
}

void sfb_share_picture_set(struct sfb_share_picture *p, const guint8 *bgrx, gsize stride, guint w, guint h)
{
	if (w < 16 || h < 16 || w > MAX_SIDE || h > MAX_SIDE || stride < (gsize) w * 4) return;
	g_mutex_lock(&p->lock);
	if (w != p->w || h != p->h) {
		g_free(p->px);
		p->px = g_try_malloc((gsize) w * h * 4);
		p->w = p->px ? w : 0;
		p->h = p->px ? h : 0;
	}
	if (p->px) {
		for (guint y = 0; y < h; y++) memcpy(p->px + (gsize) y * w * 4, bgrx + y * stride, (gsize) w * 4);
		p->serial++;
	}
	g_mutex_unlock(&p->lock);
}

gboolean sfb_share_picture_ready(struct sfb_share_picture *p)
{
	g_mutex_lock(&p->lock);
	gboolean ready = p->px != NULL;
	g_mutex_unlock(&p->lock);
	return ready;
}

void sfb_share_picture_unref(struct sfb_share_picture *p)
{
	if (!g_atomic_int_dec_and_test(&p->refs)) return;
	g_mutex_clear(&p->lock);
	g_free(p->px);
	g_free(p);
}

/* Takes over a newer picture. The size may be another one then. */
static void take_picture(struct sfb_share *s)
{
	struct sfb_share_picture *p = s->picture;
	g_mutex_lock(&p->lock);
	if (p->px && (p->serial != s->serial || !s->now)) {
		gsize size = (gsize) p->w * p->h * 4;
		if (p->w != s->w || p->h != s->h) {
			g_free(s->now);
			g_free(s->sent);
			g_free(s->known);
			s->w = p->w;
			s->h = p->h;
			s->cols = (s->w + TILE - 1) / TILE;
			s->rows = (s->h + TILE - 1) / TILE;
			s->now = g_malloc(size);
			s->sent = g_malloc0(size);
			s->known = g_malloc0((gsize) s->cols * s->rows);
			s->next_tile = 0;
		}
		memcpy(s->now, p->px, size);
		s->serial = p->serial;
		s->dirty = TRUE;
	}
	g_mutex_unlock(&p->lock);
}

/* ------------------------------------------------------------------ */
/* sending it (the thread)                                             */
/* ------------------------------------------------------------------ */

static void send_all_again(struct sfb_share *s)
{
	if (s->known) memset(s->known, 0, (gsize) s->cols * s->rows);
	s->dirty = TRUE;
}

static RFX_RECT tile_rect(const struct sfb_share *s, guint tile)
{
	guint x = tile % s->cols * TILE, y = tile / s->cols * TILE;
	return (RFX_RECT) { (UINT16) x, (UINT16) y, (UINT16) MIN(TILE, s->w - x), (UINT16) MIN(TILE, s->h - y) };
}

static gboolean tile_differs(const struct sfb_share *s, guint tile)
{
	if (!s->known[tile]) return TRUE;
	RFX_RECT r = tile_rect(s, tile);
	for (guint y = r.y; y < (guint) r.y + r.height; y++) {
		gsize at = ((gsize) y * s->w + r.x) * 4;
		if (memcmp(s->now + at, s->sent + at, (gsize) r.width * 4)) return TRUE;
	}
	return FALSE;
}

static void tile_is_sent(struct sfb_share *s, guint tile)
{
	RFX_RECT r = tile_rect(s, tile);
	for (guint y = r.y; y < (guint) r.y + r.height; y++) {
		gsize at = ((gsize) y * s->w + r.x) * 4;
		memcpy(s->sent + at, s->now + at, (gsize) r.width * 4);
	}
	s->known[tile] = 1;
}

/* Prepares RemoteFX if the viewer knows it. */
static gboolean rfx_ready(struct sfb_share *s)
{
	rdpSettings *set = s->peer->context->settings;
	if (!freerdp_settings_get_bool(set, FreeRDP_RemoteFxCodec) || !freerdp_settings_get_uint32(set, FreeRDP_RemoteFxCodecId) ||
	    !(freerdp_settings_get_uint32(set, FreeRDP_SurfaceCommandsSupported) & SURFCMDS_STREAM_SURFACE_BITS) ||
	    freerdp_settings_get_uint32(set, FreeRDP_ColorDepth) < 32 ||
	    freerdp_settings_get_uint32(set, FreeRDP_MultifragMaxRequestSize) < 65536)
		return FALSE;
	if (!s->rfx) {
		s->rfx = rfx_context_new_ex(TRUE, THREADING_FLAGS_DISABLE_THREADS);
		s->rfx_w = 0;
		if (!s->rfx) return FALSE;
	}
	if (s->rfx_w != s->w || s->rfx_h != s->h) {
		if (!rfx_context_reset(s->rfx, s->w, s->h) ||
		    !rfx_context_set_mode(s->rfx, freerdp_settings_get_uint32(set, FreeRDP_RemoteFxRlgrMode)))
			return FALSE;
		rfx_context_set_pixel_format(s->rfx, PIXEL_FORMAT_BGRX32);
		s->rfx_w = s->w;
		s->rfx_h = s->h;
	}
	return TRUE;
}

static gboolean send_rfx(struct sfb_share *s, const RFX_RECT *rects, guint count)
{
	rdpContext *c = s->peer->context;
	size_t n = 0;
	RFX_MESSAGE_LIST *list = rfx_encode_messages(s->rfx, rects, count, s->now, s->w, s->h, (size_t) s->w * 4, &n,
						     freerdp_settings_get_uint32(c->settings, FreeRDP_MultifragMaxRequestSize));
	gboolean ok = list != NULL;
	for (size_t i = 0; ok && i < n; i++) {
		SURFACE_BITS_COMMAND cmd = { 0 };
		/* not Stream_ResetPosition(): FreeRDP before 3.24 (Debian 13) has none */
		if (!Stream_SetPosition(s->bits, 0) || !rfx_write_message(s->rfx, s->bits, rfx_message_list_get(list, i))) { ok = FALSE; break; }
		cmd.cmdType = CMDTYPE_STREAM_SURFACE_BITS;
		cmd.destRight = s->w;
		cmd.destBottom = s->h;
		cmd.bmp.bpp = 32;
		cmd.bmp.codecID = (UINT16) freerdp_settings_get_uint32(c->settings, FreeRDP_RemoteFxCodecId);
		cmd.bmp.width = (UINT16) s->w;
		cmd.bmp.height = (UINT16) s->h;
		cmd.bmp.bitmapDataLength = (UINT32) Stream_GetPosition(s->bits);
		cmd.bmp.bitmapData = Stream_Buffer(s->bits);
		cmd.skipCompression = TRUE;
		ok = c->update->SurfaceBits(c, &cmd);
	}
	if (list) rfx_message_list_free(list);
	return ok;
}

#if FREERDP_VERSION_MAJOR == 3 && FREERDP_VERSION_MINOR < 18
/* freerdp_bitmap_compress_planar() of these versions (Debian 13 has 3.15) loses the sign
 * of the differences between lines: the colours come out wrong. [MS-RDPEGDI] 3.1.9. */
#define OWN_PLANAR 1

/* A line of a plane: up to 15 bytes as they are, then how many times the last is repeated. */
static BYTE *planar_line(BYTE *out, const BYTE *in, guint w)
{
	guint x = 0;
	while (x < w) {
		guint raw = 0, run = 0;
		for (;; raw++) {
			BYTE last = x + raw ? in[x + raw - 1] : 0;
			for (run = 0; x + raw + run < w && in[x + raw + run] == last; run++) ;
			if (run >= 3 || x + raw >= w || raw == 15) break;
		}
		if (run < 3) run = 0;
		if (raw) run = MIN(run, 15);          /* longer ones have no room for the bytes */
		else run = MIN(run, 47);
		*out++ = (BYTE) (run >= 32 ? (run - 32) << 4 | 2 : run >= 16 ? (run - 16) << 4 | 1 : raw << 4 | run);
		memcpy(out, in + x, raw);
		out += raw;
		x += raw + run;
	}
	return out;
}

/* px: BGRX, TILE to a line. out has room for twice that. The last line goes first. */
static UINT32 planar_tile(const BYTE *px, guint w, guint h, BYTE *out)
{
	BYTE *end = out, line[TILE];
	*end++ = PLANAR_FORMAT_HEADER_NA | PLANAR_FORMAT_HEADER_RLE;
	for (int c = 2; c >= 0; c--)                  /* red, green, blue */
		for (guint y = 0; y < h; y++) {
			for (guint x = 0; x < w; x++) {
				const BYTE *p = px + ((h - 1 - y) * TILE + x) * 4 + c;
				int d = y ? (gint8) (BYTE) (*p - p[TILE * 4]) : 0;
				line[x] = !y ? *p : (BYTE) (d >= 0 ? d * 2 : -d * 2 - 1);
			}
			end = planar_line(end, line, w);
		}
	return (UINT32) (end - out);
}
#endif

/* One tile, exactly as it is. 0 = could not be made. */
static UINT32 encode_tile(struct sfb_share *s, const RFX_RECT *r, BYTE *out, UINT32 size, UINT32 depth)
{
	/* the size of a bitmap has to be a multiple of 4 */
	BYTE px[TILE * TILE * 4];
	guint w = (r->width + 3u) & ~3u, h = (r->height + 3u) & ~3u;
	for (guint y = 0; y < h; y++) {
		const guint8 *from = s->now + ((gsize) (r->y + MIN(y, r->height - 1u)) * s->w + r->x) * 4;
		memcpy(px + y * TILE * 4, from, (gsize) r->width * 4);
		for (guint x = r->width; x < w; x++) memcpy(px + (y * TILE + x) * 4, from + (r->width - 1u) * 4, 4);
	}
	UINT32 len = size;
	if (depth < 32)
		return interleaved_compress(s->interleaved, out, &len, w, h, px, PIXEL_FORMAT_BGRX32, TILE * 4,
					    0, 0, NULL, depth) ? len : 0;
#ifdef OWN_PLANAR
	return planar_tile(px, w, h, out);
#else
	return freerdp_bitmap_compress_planar(s->planar, px, PIXEL_FORMAT_BGRX32, w, h, TILE * 4, out, &len) ? len : 0;
#endif
}

/* A part of what has changed. FALSE: the connection is of no use any more. */
static gboolean send_some(struct sfb_share *s)
{
	rdpContext *c = s->peer->context;
	const UINT32 depth = freerdp_settings_get_uint32(c->settings, FreeRDP_ColorDepth);
	const gboolean rfx = rfx_ready(s);
	const guint count = s->cols * s->rows;
	RFX_RECT late[ROUND_TILES];
	guint late_tiles[ROUND_TILES], n_late = 0, looked;
	gsize bytes = 0;

	for (looked = 0; looked < count && bytes < ROUND_BYTES && n_late < ROUND_TILES; looked++) {
		guint tile = s->next_tile;
		s->next_tile = (tile + 1) % count;
		if (!tile_differs(s, tile)) continue;
		BYTE data[TILE * TILE * 4 * 2];
		RFX_RECT r = tile_rect(s, tile);
		UINT32 len = encode_tile(s, &r, data, sizeof data, depth);
		if (rfx && (!len || len > LONG_TILE)) {
			late[n_late] = r;
			late_tiles[n_late++] = tile;
			continue;
		}
		if (!len) return FALSE;
		BITMAP_DATA b = { 0 };
		b.destLeft = r.x;
		b.destTop = r.y;
		b.destRight = (UINT32) r.x + r.width - 1;
		b.destBottom = (UINT32) r.y + r.height - 1;
		b.width = (r.width + 3u) & ~3u;
		b.height = (r.height + 3u) & ~3u;
		b.bitsPerPixel = depth;
		b.compressed = TRUE;
		b.bitmapLength = b.cbCompMainBodySize = len;
		b.cbScanWidth = b.width * ((depth + 7) / 8);
		b.cbUncompressedSize = b.cbScanWidth * b.height;
		b.bitmapDataStream = data;
		/* one in each: new viewers do not take more */
		BITMAP_UPDATE update = { .number = 1, .rectangles = &b };
		if (!c->update->BitmapUpdate(c, &update)) return FALSE;
		tile_is_sent(s, tile);
		bytes += len;
	}
	if (n_late) {
		if (!send_rfx(s, late, n_late)) return FALSE;
		for (guint i = 0; i < n_late; i++) tile_is_sent(s, late_tiles[i]);
	}
	if (looked == count && !n_late && !bytes) s->dirty = FALSE;
	if (!s->shown) log_text("share: the viewer gets %ux%u, %u bits%s", s->w, s->h, depth, rfx ? ", RemoteFX" : "");
	s->shown = TRUE;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* who controls the screen (the thread)                                */
/* ------------------------------------------------------------------ */

static void say_control(struct sfb_share *s, int state)
{
	guint id = s->id;
	dispatch_async(s->queue, ^{
		struct sfb_share *v = g_hash_table_lookup(shares, GUINT_TO_POINTER(id));
		if (v) v->cb.control(v->ctx, state);
	});
}

static void put(GByteArray *to, guint32 value, int bytes)
{
	for (int i = 0; i < bytes; i++) {
		guint8 b = (guint8) (value >> (8 * i));
		g_byte_array_append(to, &b, 1);
	}
}

static void put_participant(struct sfb_share *s, GByteArray *m, guint flags)
{
	const guint n = (guint) s->name_len;
	put(m, 8, 2); put(m, 16 + 2 * n, 2); put(m, VIEWER, 4); put(m, GROUP, 4); put(m, flags, 2); put(m, n, 2);
	for (guint i = 0; i < n; i++) put(m, s->name[i], 2);
}

/* mark: four bytes at the end of the request of a real SfB, not in the document. They look
 * like an address in its memory and go back to it: a viewer that finds a message too
 * short closes the connection ([MS-RDPEMC] note 22). */
static void put_response(GByteArray *m, guint flags, const BYTE *mark)
{
	put(m, 13, 2); put(m, mark ? 18 : 14, 2); put(m, flags, 2); put(m, VIEWER, 4); put(m, 0, 4);
	if (mark) g_byte_array_append(m, mark, 4);
}

static void send_on(struct sfb_share *s, const char *name, GByteArray *m)
{
	UINT16 channel = WTSChannelGetId(s->peer, name);
	rdpSettings *set = s->peer->context->settings;
	/* SendChannelData() would leave the last flag out for a viewer that has asked for
	 * the header of the channel ([MS-RDPBCGR] 2.2.6.1.1) */
	UINT32 flags = CHANNEL_FLAG_FIRST | CHANNEL_FLAG_LAST;
	for (UINT32 i = 0; i < freerdp_settings_get_uint32(set, FreeRDP_ChannelCount); i++) {
		const CHANNEL_DEF *c = freerdp_settings_get_pointer_array(set, FreeRDP_ChannelDefArray, i);
		if (c && !g_ascii_strncasecmp(c->name, name, sizeof c->name) && (c->options & CHANNEL_OPTION_SHOW_PROTOCOL))
			flags |= CHANNEL_FLAG_SHOW_PROTOCOL;
	}
	if (channel) {
		char *what = g_strdup_printf("share: %s sent", name);
		sfb_rdp_log_bytes(what, m->data, m->len);
		g_free(what);
		if (!s->peer->SendChannelPacket(s->peer, channel, m->len, flags, m->data, m->len))
			log_text("share: could not send on the channel %s", name);
	}
	g_byte_array_unref(m);
}

static void send_orders(struct sfb_share *s, GByteArray *m)
{
	send_on(s, CONTROL_CHANNEL, m);
}

/* Word for word what a real SfB was seen to say to a viewer, and in this order. */
static void introduce(struct sfb_share *s)
{
	GByteArray *m = g_byte_array_new();
	put_participant(s, m, 1 | 4);
	send_orders(s, m);
	m = g_byte_array_new();
	put(m, 1, 2); put(m, 5, 2); put(m, 0, 1);   /* the whole screen: no programs are left out */
	send_orders(s, m);
	m = g_byte_array_new();
	put_participant(s, m, 1);
	send_orders(s, m);
	s->greeted_at = g_get_monotonic_time();
}

/* How long, in ms, until it is said that one may ask for the control. */
static DWORD offer_wait(struct sfb_share *s)
{
	if (!s->greeted || s->offered) return INFINITE;
	gint64 left = OFFER_DELAY - (g_get_monotonic_time() - s->greeted_at) / 1000;
	return left > 0 ? (DWORD) left : 0;
}

/* The viewer may ask for the control. The first picture waits for this: over a slow line
 * the message would come long after it. */
static void offer(struct sfb_share *s)
{
	if (offer_wait(s)) return;
	s->offered = TRUE;
	if (!WTSChannelGetId(s->peer, CONTROL_CHANNEL)) return;
	if (!s->asked) {
		GByteArray *m = g_byte_array_new();
		put_participant(s, m, 1);
		send_orders(s, m);
		m = g_byte_array_new();
		put_participant(s, m, 1 | 8);
		send_orders(s, m);
		say_control(s, SFB_CONTROL_AVAILABLE);
	}
}

static void set_granted(struct sfb_share *s, gboolean granted)
{
	if (s->granted && !granted) s->cb.input(s->ctx, SFB_INPUT_LET_GO, 0, 0, 0);
	s->granted = granted;
	s->asked = FALSE;
	say_control(s, granted ? SFB_CONTROL_GRANTED : SFB_CONTROL_AVAILABLE);
}

/* The flags are those a real SfB was seen to use; 8 = may ask. */
static void user_decides(struct sfb_share *s, gboolean allow)
{
	/* it may have thought better of it: nobody gets what they do not ask for */
	if (allow ? !s->asked : !s->asked && !s->granted) return;
	log_text("share: the viewer %s", allow ? "may control the screen" : "may not control the screen");
	GByteArray *m = g_byte_array_new();
	put_participant(s, m, allow ? 2 : 1 | 8);
	send_orders(s, m);
	set_granted(s, allow);
}

static BOOL on_channel_data(freerdp_peer *p, UINT16 channel, const BYTE *d, size_t len, UINT32 flags, size_t total)
{
	struct sfb_share *s = share_of(p->context);
	(void) flags; (void) total;
	if (!channel) return TRUE;
	if (channel != WTSChannelGetId(p, CONTROL_CHANNEL)) {
		if (!s->other_heard) sfb_rdp_log_bytes("share: another channel received", d, len);
		s->other_heard = TRUE;
		return TRUE;
	}
	sfb_rdp_log_bytes("share: control received", d, len);
	/* the only message there is for us is short, and comes in one piece */
	for (; len >= 4; ) {
		gsize size = d[2] | (gsize) d[3] << 8;
		if (size < 4 || size > len) break;
		if (d[0] == 9 && !d[1] && size >= 10 && (d[6] | d[7] << 8 | d[8] << 16) == VIEWER && !d[9]) {
			gboolean wants = (d[4] & 2) != 0;
			log_text("share: the viewer %s the control", wants ? "asks for" : "gives up");
			const BYTE *mark = size >= 14 ? d + 10 : NULL;
			GByteArray *m = g_byte_array_new();
			if (wants && !s->granted) {
				/* a real SfB also says flags 0 here; they would take the right to look away */
				put_response(m, 0, mark);
				if (!s->asked) say_control(s, SFB_CONTROL_REQUESTED);
				s->asked = TRUE;
			} else {
				put_response(m, wants ? 2 : 1, mark);
				if (!wants && (s->granted || s->asked)) set_granted(s, FALSE);
			}
			send_orders(s, m);
		}
		d += size;
		len -= size;
	}
	return TRUE;
}

static void user_input(struct sfb_share *s, int kind, int x, int y, int value)
{
	if (s->granted) s->cb.input(s->ctx, kind, x, y, value);
}

static BOOL on_mouse(rdpInput *input, UINT16 flags, UINT16 px, UINT16 py)
{
	struct sfb_share *s = share_of(input->context);
	if (!s->w || !s->h) return TRUE;
	int x = MIN(px, (int) s->w - 1), y = MIN(py, (int) s->h - 1);
	if (flags & (PTR_FLAGS_WHEEL | PTR_FLAGS_HWHEEL)) {
		int turn = flags & 0xff;
		if (flags & PTR_FLAGS_WHEEL_NEGATIVE) turn -= 256;
		user_input(s, flags & PTR_FLAGS_WHEEL ? SFB_INPUT_WHEEL : SFB_INPUT_HWHEEL, x, y, turn);
		return TRUE;
	}
	if (flags & PTR_FLAGS_MOVE) user_input(s, SFB_INPUT_MOVE, x, y, 0);
	const int down = (flags & PTR_FLAGS_DOWN) != 0;
	if (flags & PTR_FLAGS_BUTTON1) user_input(s, SFB_INPUT_LEFT, x, y, down);
	if (flags & PTR_FLAGS_BUTTON2) user_input(s, SFB_INPUT_RIGHT, x, y, down);
	if (flags & PTR_FLAGS_BUTTON3) user_input(s, SFB_INPUT_MIDDLE, x, y, down);
	return TRUE;
}

static BOOL on_key(rdpInput *input, UINT16 flags, UINT8 code)
{
	int key = sfb_rdp_key_of(code | (flags & KBD_FLAGS_EXTENDED ? 0x100u : 0));
	if (key >= 0) user_input(share_of(input->context), SFB_INPUT_KEY, key, 0, !(flags & KBD_FLAGS_RELEASE));
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* FreeRDP server (the thread)                                         */
/* ------------------------------------------------------------------ */

/* A key of our own for this run of the program: the call itself is already
 * encrypted and says who is who, RDP only wants to have one. */
static gboolean set_key(rdpSettings *s)
{
	static GMutex lock;
	static gchar *key_pem, *cert_pem;
	g_mutex_lock(&lock);
	if (!key_pem) {
		EVP_PKEY *pkey = EVP_RSA_gen(2048);
		X509 *x = X509_new();
		BIO *k = BIO_new(BIO_s_mem()), *c = BIO_new(BIO_s_mem());
		if (pkey && x && k && c) {
			X509_set_version(x, 2);
			ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
			X509_gmtime_adj(X509_getm_notBefore(x), -86400);
			X509_gmtime_adj(X509_getm_notAfter(x), 365 * 86400L);
			X509_set_pubkey(x, pkey);
			X509_NAME_add_entry_by_txt((void *) X509_get_subject_name(x), "CN", MBSTRING_ASC,
						   (const guchar *) "BizLink", -1, -1, 0);
			X509_set_issuer_name(x, X509_get_subject_name(x));
			char *text;
			if (X509_sign(x, pkey, EVP_sha256()) &&
			    PEM_write_bio_PrivateKey_traditional(k, pkey, NULL, NULL, 0, NULL, NULL) &&
			    PEM_write_bio_X509(c, x)) {
				long n = BIO_get_mem_data(c, &text);
				cert_pem = g_strndup(text, (gsize) n);
				n = BIO_get_mem_data(k, &text);
				key_pem = g_strndup(text, (gsize) n);
			}
		}
		BIO_free(k);
		BIO_free(c);
		X509_free(x);
		EVP_PKEY_free(pkey);
	}
	rdpPrivateKey *key = key_pem ? freerdp_key_new_from_pem(key_pem) : NULL;
	rdpCertificate *cert = cert_pem ? freerdp_certificate_new_from_pem(cert_pem) : NULL;
	g_mutex_unlock(&lock);
	if (key && cert && freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerRsaKey, key, 1)) {
		if (freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerCertificate, cert, 1)) return TRUE;
	} else {
		freerdp_key_free(key);
	}
	freerdp_certificate_free(cert);
	return FALSE;
}

static gboolean set_size(struct sfb_share *s)
{
	rdpSettings *set = s->peer->context->settings;
	return freerdp_settings_set_uint32(set, FreeRDP_DesktopWidth, s->w) &&
	       freerdp_settings_set_uint32(set, FreeRDP_DesktopHeight, s->h);
}

/* The size of the screen is ours, whatever the viewer has asked for. */
static BOOL on_capabilities(freerdp_peer *p)
{
	struct sfb_share *s = share_of(p->context);
	take_picture(s);
	return !s->now || set_size(s);
}

static BOOL on_post_connect(freerdp_peer *p)
{
	rdpSettings *s = p->context->settings;
	log_text("share: a viewer has connected, encryption %u, %u channels",
		 freerdp_settings_get_uint32(s, FreeRDP_EncryptionMethods),
		 freerdp_settings_get_uint32(s, FreeRDP_ChannelCount));
	for (UINT32 i = 0; i < freerdp_settings_get_uint32(s, FreeRDP_ChannelCount); i++) {
		const CHANNEL_DEF *c = freerdp_settings_get_pointer_array(s, FreeRDP_ChannelDefArray, i);
		if (!c) continue;
		log_text("share: channel %.8s, options 0x%x", c->name, (guint) c->options);
	}
	return TRUE;
}

static BOOL on_activate(freerdp_peer *p)
{
	struct sfb_share *s = share_of(p->context);
	s->active = TRUE;
	send_all_again(s);
	if (!s->greeted) {
		s->greeted = TRUE;
		introduce(s);
	}
	return TRUE;
}

static BOOL on_suppress(rdpContext *context, BYTE allow, const RECTANGLE_16 *area)
{
	struct sfb_share *s = share_of(context);
	(void) area;
	s->hidden = !allow;   /* the viewer's window is minimized */
	if (allow) send_all_again(s);
	return TRUE;
}

static BOOL on_refresh(rdpContext *context, BYTE count, const RECTANGLE_16 *areas)
{
	(void) count; (void) areas;
	send_all_again(share_of(context));
	return TRUE;
}

static gboolean configure(freerdp_peer *p)
{
	rdpSettings *s = p->context->settings;
	static const struct { FreeRDP_Settings_Keys_Bool key; BOOL value; } flags[] = {
		{ FreeRDP_RdpSecurity, TRUE }, { FreeRDP_TlsSecurity, FALSE }, { FreeRDP_NlaSecurity, FALSE },
		{ FreeRDP_ExtSecurity, FALSE }, { FreeRDP_RdstlsSecurity, FALSE },
		{ FreeRDP_NetworkAutoDetect, FALSE }, { FreeRDP_SupportMultitransport, FALSE },
		{ FreeRDP_SupportHeartbeatPdu, FALSE }, { FreeRDP_SupportGraphicsPipeline, FALSE },
		{ FreeRDP_SupportDynamicChannels, FALSE }, { FreeRDP_NSCodec, FALSE },
		{ FreeRDP_RemoteFxCodec, TRUE }, { FreeRDP_SuppressOutput, TRUE }, { FreeRDP_RefreshRect, TRUE },
		{ FreeRDP_HasHorizontalWheel, TRUE },
		{ FreeRDP_WaitForOutputBufferFlush, FALSE },   /* a slow line is not a broken one: see serve() */
	};
	for (guint i = 0; i < G_N_ELEMENTS(flags); i++)
		if (!freerdp_settings_set_bool(s, flags[i].key, flags[i].value)) return FALSE;
	return set_key(s) &&
	       freerdp_settings_set_uint32(s, FreeRDP_EncryptionLevel, ENCRYPTION_LEVEL_CLIENT_COMPATIBLE) &&
	       freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32) &&
	       freerdp_settings_set_uint32(s, FreeRDP_MultifragMaxRequestSize, 0x3EFFFF);
}

static gboolean server_new(struct sfb_share *s)
{
	freerdp_peer *p = freerdp_peer_new(s->peer_fd);
	if (!p) return FALSE;
	s->peer_fd = -1;   /* FreeRDP closes it */
	s->peer = p;
	p->ContextSize = sizeof(struct share_context);
	if (!freerdp_peer_context_new(p)) return FALSE;
	((struct share_context *) p->context)->share = s;
	if (!configure(p)) return FALSE;
	p->Capabilities = on_capabilities;
	p->PostConnect = on_post_connect;
	p->Activate = on_activate;
	if (!p->Initialize(p)) return FALSE;
	p->ReceiveChannelData = on_channel_data;
	p->context->input->MouseEvent = on_mouse;
	p->context->input->KeyboardEvent = on_key;
	p->context->update->SuppressOutput = on_suppress;
	p->context->update->RefreshRect = on_refresh;
	return TRUE;
}

static void serve(struct sfb_share *s)
{
	freerdp_peer *p = s->peer;
	while (!g_atomic_int_get(&s->stopping)) {
		take_picture(s);
		if (s->active && s->now) {
			rdpSettings *set = p->context->settings;
			if (freerdp_settings_get_uint32(set, FreeRDP_DesktopWidth) != s->w ||
			    freerdp_settings_get_uint32(set, FreeRDP_DesktopHeight) != s->h) {
				log_text("share: the size is %ux%u now", s->w, s->h);
				s->active = FALSE;   /* until the viewer is activated anew */
				if (!set_size(s) || !p->context->update->DesktopResize(p->context)) return;
			}
		}
		int full = p->IsWriteBlocked(p) ? p->DrainOutputBuffer(p) : 0;
		if (full < 0) return;
		gboolean send = !full && s->active && s->now && s->dirty && !s->hidden && s->offered;

		HANDLE handles[MAXIMUM_WAIT_OBJECTS];
		DWORD n = p->GetEventHandles(p, handles, MAXIMUM_WAIT_OBJECTS - 1);
		if (!n) return;
		handles[n++] = s->wake;
		if (WaitForMultipleObjects(n, handles, FALSE, send ? 0 : full ? MIN(FULL_WAIT, offer_wait(s)) : offer_wait(s)) == WAIT_FAILED) return;
		ResetEvent(s->wake);
		if (g_atomic_int_get(&s->stopping) || !p->CheckFileDescriptor(p)) return;
		int order = g_atomic_int_exchange(&s->order, 0);
		if (order) user_decides(s, order == 2);
		if (s->active && send && !send_some(s)) return;
		offer(s);
	}
}

static gpointer server_main(gpointer data)
{
	struct sfb_share *s = data;
	s->planar = freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_NA | PLANAR_FORMAT_HEADER_RLE, TILE, TILE);
	s->interleaved = bitmap_interleaved_context_new(TRUE);
	s->bits = Stream_New(NULL, 65536);
	if (s->planar && s->interleaved && s->bits && server_new(s)) serve(s);
	else log_text("share: could not start the RDP server");

	gboolean stopped = g_atomic_int_get(&s->stopping);
	if (s->granted) s->cb.input(s->ctx, SFB_INPUT_LET_GO, 0, 0, 0);
	if (!stopped) log_text("share: the viewer has gone");
	if (s->peer) {
		if (s->peer->context) {
			if (!stopped) s->peer->Disconnect(s->peer);
			freerdp_peer_context_free(s->peer);
		}
		freerdp_peer_free(s->peer);
	}
	freerdp_bitmap_planar_context_free(s->planar);
	bitmap_interleaved_context_free(s->interleaved);
	rfx_context_free(s->rfx);
	if (s->bits) Stream_Free(s->bits, TRUE);
	g_free(s->now);
	g_free(s->sent);
	g_free(s->known);

	guint id = s->id;
	gboolean shown = s->shown;
	dispatch_async(s->queue, ^{
		struct sfb_share *v = g_hash_table_lookup(shares, GUINT_TO_POINTER(id));
		if (v) v->cb.ended(v->ctx, shown);
	});
	return NULL;
}

/* ------------------------------------------------------------------ */
/* our end (queue)                                                     */
/* ------------------------------------------------------------------ */

struct sfb_share *sfb_share_open(dispatch_queue_t queue, struct sfb_share_picture *picture, const char *viewer,
				  const struct sfb_share_callbacks *cb, void *ctx)
{
	sfb_rdp_init();
	if (!shares) shares = g_hash_table_new(NULL, NULL);
	struct sfb_share *s = g_new0(struct sfb_share, 1);
	s->wake = CreateEvent(NULL, TRUE, FALSE, NULL);
	s->pipe = s->wake ? sfb_pipe_open(queue, SOCKET_BUFFER, cb->output, ctx, &s->peer_fd) : NULL;
	if (!s->pipe) {
		if (s->wake) CloseHandle(s->wake);
		g_free(s);
		return NULL;
	}
	s->id = next_id++;
	s->queue = queue;
	s->cb = *cb;
	s->ctx = ctx;
	s->name = g_utf8_to_utf16(viewer ? viewer : "", -1, NULL, &s->name_len, NULL);
	if (!s->name || s->name_len > 1024) s->name_len = 0;
	s->picture = picture;
	g_atomic_int_inc(&picture->refs);
	g_hash_table_insert(shares, GUINT_TO_POINTER(s->id), s);
	s->thread = g_thread_new("rdp-share", server_main, s);
	return s;
}

void sfb_share_input(struct sfb_share *s, const guint8 *data, gsize len) { sfb_pipe_write(s->pipe, data, len); }
void sfb_share_resume(struct sfb_share *s) { sfb_pipe_resume(s->pipe); }
void sfb_share_changed(struct sfb_share *s) { SetEvent(s->wake); }

void sfb_share_control(struct sfb_share *s, gboolean allow)
{
	g_atomic_int_set(&s->order, 1 + !!allow);
	SetEvent(s->wake);
}

void sfb_share_stop(struct sfb_share *s)
{
	if (!s) return;
	g_hash_table_remove(shares, GUINT_TO_POINTER(s->id));
	g_atomic_int_set(&s->stopping, 1);
	SetEvent(s->wake);
	sfb_pipe_shutdown(s->pipe);
	g_thread_join(s->thread);
	sfb_pipe_close(s->pipe);
	if (s->peer_fd >= 0) sfb_pipe_close_peer(s->peer_fd);
	CloseHandle(s->wake);
	sfb_share_picture_unref(s->picture);
	g_free(s->name);
	g_free(s);
}
#endif /* SFB_RDP */
