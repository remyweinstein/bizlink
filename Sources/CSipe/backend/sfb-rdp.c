/* Viewer of a screen shared over RDP. GPLv2+.
 *
 * Skype for Business shares a single window or program, and the whole screen
 * with old clients, as an RDP session: the one who shares is the RDP server,
 * the viewer is the client. The bytes of that session go inside x-data RTP
 * packets of the m=applicationsharing line, without anything around them
 * ([MS-SDPEXT] 3.1.5.18). FreeRDP runs here on a thread of its own and talks
 * to one end of a socket pair; the other end is carried by the call.
 *
 * The other side is not trusted: FreeRDP's virtual channels are not built, and it
 * is told nothing about this computer. The one channel there is, "encomsp"
 * ([MS-RDPEMC]), is read here: it says who may control the screen. The mouse and
 * the keyboard go to the other side only while it lets us.
 */
#ifdef SFB_RDP
#include "sfb-rdp.h"

#include <string.h>

#include <freerdp/freerdp.h>
#include <freerdp/input.h>
#include <freerdp/channels/channels.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/graphics.h>
#include <freerdp/settings.h>
#include <freerdp/transport_io.h>
#include <freerdp/codec/color.h>
#include <winpr/synch.h>
#include <winpr/wlog.h>
#include <winpr/wtsapi.h>

#include "csipe.h"
#include "sfb-pipe.h"

#define FRAME_INTERVAL_US (33 * 1000)
#define MAX_SIDE 8192
#define SOCKET_BUFFER (256 * 1024)
#define MAX_ORDERS (256u << 10)
#define MAX_INPUTS 4096
#define CONTROL_CHANNEL "encomsp"

/* what the user does, on its way to the thread: an sfb_input, or this */
#define WANT_CONTROL (-1)
struct input { int kind, x, y, value; };

struct sfb_rdp {
	guint id;
	dispatch_queue_t queue;
	struct sfb_rdp_callbacks cb;
	void *ctx;

	struct sfb_pipe *pipe;     /* queue */

	/* the thread */
	GThread *thread;
	freerdp *instance;
	int peer_fd;               /* FreeRDP's end, until it takes it */
	HANDLE wake;
	volatile gint refresh, stopping;
	gboolean dirty, shown;
	gint64 last_frame;
	guint8 *out;
	gsize out_size;

	/* the pointer of the one who shares: RDP sends it apart from the picture */
	struct cursor *cursor;
	gboolean cursor_placed;
	int cursor_x, cursor_y;

	GMutex input_lock;
	GArray *inputs;            /* struct input */

	/* the thread: who we are for the one who shares, and what we may do */
	GByteArray *orders;        /* a message that comes in parts */
	gboolean known, may_control, asked;
	guint32 participant;
	int told_state;            /* the last sfb_control given to the callback */
	guint told_w, told_h, width, height;
	guint8 keys[512];          /* scan codes held down, the extended ones from 256 */
	guint buttons;             /* PTR_FLAGS_BUTTON* held down */
	int mouse_x, mouse_y;
};

struct viewer_context {
	rdpContext base;
	struct sfb_rdp *rdp;
};

struct cursor {
	rdpPointer base;
	BYTE *argb;
};

/* queue only: viewers that were not stopped */
static GHashTable *viewers;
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

static struct sfb_rdp *rdp_of(rdpContext *context)
{
	return ((struct viewer_context *) context)->rdp;
}

/* ------------------------------------------------------------------ */
/* the picture (viewer thread)                                         */
/* ------------------------------------------------------------------ */

static BOOL size_ok(UINT32 w, UINT32 h)
{
	if (w && h && w <= MAX_SIDE && h <= MAX_SIDE) return TRUE;
	log_text("rdp: refused a picture of %ux%u", w, h);
	return FALSE;
}

static void draw_cursor(struct sfb_rdp *r, guint w, guint h)
{
	struct cursor *c = r->cursor;
	if (!c || !c->argb || !r->cursor_placed) return;
	int left = r->cursor_x - (int) c->base.xPos;
	int top = r->cursor_y - (int) c->base.yPos;
	for (int y = 0; y < (int) c->base.height; y++) {
		if (top + y < 0 || top + y >= (int) h) continue;
		const BYTE *from = c->argb + (gsize) y * c->base.width * 4;
		guint8 *line = r->out + (gsize) (top + y) * w * 4;
		for (int x = 0; x < (int) c->base.width; x++, from += 4) {
			if (left + x < 0 || left + x >= (int) w) continue;
			guint8 *to = line + (gsize) (left + x) * 4;
			guint a = from[3];
			for (int i = 0; i < 3; i++)
				to[i] = (guint8) ((from[i] * a + to[i] * (255 - a)) / 255);
		}
	}
}

static void tell_control(struct sfb_rdp *r, gboolean refused);

static void show_frame(struct sfb_rdp *r)
{
	rdpGdi *gdi = r->instance->context->gdi;
	r->dirty = FALSE;
	r->last_frame = g_get_monotonic_time();
	if (!gdi || !gdi->primary_buffer || gdi->width <= 0 || gdi->height <= 0) return;

	guint w = (guint) gdi->width, h = (guint) gdi->height;
	gsize size = (gsize) w * h * 4;
	if (size != r->out_size) {
		g_free(r->out);
		r->out = g_try_malloc(size);
		r->out_size = r->out ? size : 0;
		if (!r->out) return;
		log_text("rdp: picture %ux%u", w, h);
	}
	for (guint y = 0; y < h; y++) {
		/* opaque: the fourth byte is whatever the drawing left there */
		const guint32 *from = (const guint32 *) (void *) (gdi->primary_buffer + (gsize) y * gdi->stride);
		guint32 *to = (guint32 *) (void *) (r->out + (gsize) y * w * 4);
		for (guint x = 0; x < w; x++) to[x] = from[x] | 0xff000000u;
	}
	draw_cursor(r, w, h);
	r->shown = TRUE;
	r->width = w;
	r->height = h;
	r->cb.frame(r->ctx, r->out, size, w, h);
	tell_control(r, FALSE);
}

static BOOL on_begin_paint(rdpContext *context)
{
	HGDI_WND hwnd = context->gdi->primary->hdc->hwnd;
	hwnd->invalid->null = TRUE;
	hwnd->ninvalid = 0;
	return TRUE;
}

static BOOL on_end_paint(rdpContext *context)
{
	if (!context->gdi->primary->hdc->hwnd->invalid->null)
		rdp_of(context)->dirty = TRUE;
	return TRUE;
}

static BOOL on_resize(rdpContext *context)
{
	UINT32 w = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopWidth);
	UINT32 h = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopHeight);
	log_text("rdp: the size is %ux%u now", w, h);
	return size_ok(w, h) && gdi_resize(context->gdi, w, h);
}

static BOOL cursor_new(rdpContext *context, rdpPointer *pointer)
{
	struct cursor *c = (struct cursor *) pointer;
	if (!pointer->width || !pointer->height || pointer->width > 384 || pointer->height > 384)
		return FALSE;
	c->argb = calloc((size_t) pointer->width * pointer->height, 4);
	return c->argb && freerdp_image_copy_from_pointer_data(c->argb, PIXEL_FORMAT_BGRA32, 0, 0, 0,
							       pointer->width, pointer->height,
							       pointer->xorMaskData, pointer->lengthXorMask,
							       pointer->andMaskData, pointer->lengthAndMask,
							       pointer->xorBpp, &context->gdi->palette);
}

static void cursor_free(rdpContext *context, rdpPointer *pointer)
{
	struct sfb_rdp *r = rdp_of(context);
	struct cursor *c = (struct cursor *) pointer;
	if (r->cursor == c) r->cursor = NULL;
	free(c->argb);
	c->argb = NULL;
}

static BOOL cursor_set(rdpContext *context, rdpPointer *pointer)
{
	struct sfb_rdp *r = rdp_of(context);
	r->cursor = (struct cursor *) pointer;
	r->dirty = TRUE;
	return TRUE;
}

static BOOL cursor_none(rdpContext *context)
{
	struct sfb_rdp *r = rdp_of(context);
	r->cursor = NULL;
	r->dirty = TRUE;
	return TRUE;
}

static BOOL cursor_move(rdpContext *context, UINT32 x, UINT32 y)
{
	struct sfb_rdp *r = rdp_of(context);
	r->cursor_x = (int) MIN(x, MAX_SIDE);
	r->cursor_y = (int) MIN(y, MAX_SIDE);
	r->cursor_placed = TRUE;
	r->dirty = TRUE;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* control of the screen (viewer thread)                               */
/* ------------------------------------------------------------------ */

/* [MS-RDPEMC] 2.2.1, 2.2.4 */
enum {
	PARTICIPANT_REMOVED = 7, PARTICIPANT_CREATED = 8, CONTROL_CHANGE = 9,
	GRAPHICS_PAUSED = 10, GRAPHICS_RESUMED = 11, CONTROL_RESPONSE = 13
};
/* 8 is not in the document: SfB sets it while we may ask, and takes it away until it has answered */
enum { MAY_INTERACT = 2, IS_PARTICIPANT = 4, MAY_ASK = 8 };
enum { REQUEST_VIEW = 1, REQUEST_INTERACT = 2 };

static int control_state(const struct sfb_rdp *r)
{
	if (!r->known) return SFB_CONTROL_NONE;
	if (r->may_control) return SFB_CONTROL_GRANTED;
	return r->asked ? SFB_CONTROL_REQUESTED : SFB_CONTROL_AVAILABLE;
}

static void tell_control(struct sfb_rdp *r, gboolean refused)
{
	int state = control_state(r);
	guint w = r->width, h = r->height, id = r->id;
	if (!refused && state == r->told_state &&
	    (state == SFB_CONTROL_NONE || (w == r->told_w && h == r->told_h)))
		return;
	r->told_state = state;
	r->told_w = w;
	r->told_h = h;
	if (refused) state = SFB_CONTROL_REFUSED;
	dispatch_async(r->queue, ^{
		struct sfb_rdp *v = g_hash_table_lookup(viewers, GUINT_TO_POINTER(id));
		if (v) v->cb.control(v->ctx, state, w, h);
	});
}

/* We may, or may not any more. */
static void set_may_control(struct sfb_rdp *r, gboolean may)
{
	gboolean had = control_state(r) == SFB_CONTROL_GRANTED;
	r->may_control = may;
	if (may) r->asked = FALSE;
	if (had == (control_state(r) == SFB_CONTROL_GRANTED)) return;
	memset(r->keys, 0, sizeof r->keys);
	r->buttons = 0;
	/* the digits of the number pad are digits */
	if (!had) (void) freerdp_input_send_synchronize_event(r->instance->context->input, KBD_SYNC_NUM_LOCK);
}

static guint32 u32_at(const guint8 *p)
{
	return (guint32) p[0] | (guint32) p[1] << 8 | (guint32) p[2] << 16 | (guint32) p[3] << 24;
}

/* One message without its header. Windows, programs and names are of no use to us. */
static void control_order(struct sfb_rdp *r, guint type, const guint8 *p, gsize len)
{
	gboolean refused = FALSE;
	switch (type) {
	case PARTICIPANT_CREATED: {   /* also when the rights have changed */
		if (len < 10) break;
		guint32 who = u32_at(p);
		guint flags = p[8] | (guint) p[9] << 8;
		log_text("rdp: participant %u, flags 0x%x", who, flags);
		if (flags & IS_PARTICIPANT) {
			r->known = TRUE;
			r->participant = who;
		}
		if (r->known && who == r->participant) {
			refused = r->asked && (flags & MAY_ASK) && !(flags & MAY_INTERACT);
			if (refused) r->asked = FALSE;
			set_may_control(r, (flags & MAY_INTERACT) != 0);
		}
		break;
	}
	case PARTICIPANT_REMOVED:
		if (len < 4) break;
		log_text("rdp: participant %u has left", u32_at(p));
		if (r->known && u32_at(p) == r->participant) {
			set_may_control(r, FALSE);
			r->known = r->asked = FALSE;
		}
		break;
	case CONTROL_RESPONSE:
		if (len < 10) break;
		log_text("rdp: answer about control for %u: flags 0x%x, reason 0x%x", u32_at(p + 2),
			 p[0] | (guint) p[1] << 8, u32_at(p + 6));
		if (r->known && u32_at(p + 2) == r->participant && r->asked && u32_at(p + 6)) {
			r->asked = FALSE;
			refused = TRUE;
		}
		break;
	case GRAPHICS_PAUSED:
	case GRAPHICS_RESUMED:
		log_text("rdp: the picture is %s", type == GRAPHICS_PAUSED ? "paused" : "resumed");
		break;
	default:
		break;
	}
	tell_control(r, refused);
}

void sfb_rdp_log_bytes(const char *what, const guint8 *data, gsize len)
{
	GString *hex = g_string_new(NULL);
	for (gsize i = 0; i < len && i < 256; i++) g_string_append_printf(hex, " %02x", data[i]);
	log_text("%s: %" G_GSIZE_FORMAT " bytes%s%s", what, len, hex->str, len > 256 ? " ..." : "");
	g_string_free(hex, TRUE);
}

static void control_orders(struct sfb_rdp *r, const guint8 *p, gsize len)
{
	sfb_rdp_log_bytes("rdp: control received", p, len);
	while (len >= 4) {
		guint type = p[0] | (guint) p[1] << 8;
		gsize size = p[2] | (gsize) p[3] << 8;
		if (size < 4 || size > len) break;
		control_order(r, type, p + 4, size - 4);
		p += size;
		len -= size;
	}
	if (len) log_text("rdp: a broken message about control, %" G_GSIZE_FORMAT " bytes left", len);
}

static BOOL on_channel_data(freerdp *instance, UINT16 channel, const BYTE *data, size_t len,
			    UINT32 flags, size_t total)
{
	struct sfb_rdp *r = rdp_of(instance->context);
	if (channel != freerdp_channels_get_id_by_name(instance, CONTROL_CHANNEL)) return TRUE;
	if (flags & CHANNEL_FLAG_FIRST) g_byte_array_set_size(r->orders, 0);
	if (total > MAX_ORDERS || len > MAX_ORDERS - r->orders->len) {
		g_byte_array_set_size(r->orders, 0);
		return TRUE;
	}
	g_byte_array_append(r->orders, data, (guint) len);
	if (flags & CHANNEL_FLAG_LAST) {
		control_orders(r, r->orders->data, r->orders->len);
		g_byte_array_set_size(r->orders, 0);
	}
	return TRUE;
}

static void request_control(struct sfb_rdp *r, guint flags)
{
	guint8 order[10] = { CONTROL_CHANGE, 0, sizeof order, 0, (guint8) flags, 0 };
	for (int i = 0; i < 4; i++) order[6 + i] = (guint8) (r->participant >> (8 * i));
	UINT16 channel = freerdp_channels_get_id_by_name(r->instance, CONTROL_CHANNEL);
	log_text("rdp: asking for control, flags 0x%x, participant %u", flags, r->participant);
	if (!channel || !r->instance->SendChannelData(r->instance, channel, order, sizeof order))
		log_text("rdp: could not ask");
}

#ifdef SFB_PORTABLE
static guint scan_of(int key) { return key > 0 && key < 0x200 ? (guint) key : 0; }
int sfb_rdp_key_of(guint scan) { return scan && scan < 0x200 ? (int) scan : -1; }
#else
/* Mac key code -> PC scan code (set 1), 0x100 = extended. Command is the Ctrl of
 * Windows, as the shortcuts are the same otherwise. */
static const guint16 scan_codes[128] = {
	/* 00 */ 0x1e, 0x1f, 0x20, 0x21, 0x23, 0x22, 0x2c, 0x2d, 0x2e, 0x2f, 0x56, 0x30, 0x10, 0x11, 0x12, 0x13,
	/* 10 */ 0x15, 0x14, 0x02, 0x03, 0x04, 0x05, 0x07, 0x06, 0x0d, 0x0a, 0x08, 0x0c, 0x09, 0x0b, 0x1b, 0x18,
	/* 20 */ 0x16, 0x1a, 0x17, 0x19, 0x1c, 0x26, 0x24, 0x28, 0x25, 0x27, 0x2b, 0x33, 0x35, 0x31, 0x32, 0x34,
	/* 30 */ 0x0f, 0x39, 0x29, 0x0e, 0, 0x01, 0x1d, 0x1d, 0x2a, 0x3a, 0x38, 0x1d, 0x36, 0x138, 0x11d, 0,
	/* 40 */ 0, 0x53, 0, 0x37, 0, 0x4e, 0, 0, 0, 0, 0, 0x135, 0x11c, 0, 0x4a, 0,
	/* 50 */ 0, 0x0d, 0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0, 0x48, 0x49, 0, 0, 0,
	/* 60 */ 0x3f, 0x40, 0x41, 0x3d, 0x42, 0x43, 0, 0x57, 0, 0, 0, 0, 0, 0x44, 0, 0x58,
	/* 70 */ 0, 0, 0x152, 0x147, 0x149, 0x153, 0x3e, 0x14f, 0x3c, 0x151, 0x3b, 0x14b, 0x14d, 0x150, 0x148, 0,
};

static guint scan_of(int key) { return key >= 0 && key < (int) G_N_ELEMENTS(scan_codes) ? scan_codes[key] : 0; }

int sfb_rdp_key_of(guint scan)
{
	switch (scan) {
	case 0: return -1;
	case 0x1d: case 0x15b: return 0x37;
	case 0x15c: return 0x36;
	default: break;
	}
	for (guint i = 0; i < G_N_ELEMENTS(scan_codes); i++)
		if (scan_codes[i] == scan) return (int) i;
	return -1;
}
#endif

static void send_key(struct sfb_rdp *r, guint code, gboolean down)
{
	if (!down && !r->keys[code]) return;
	(void) freerdp_input_send_keyboard_event_ex(r->instance->context->input, down, r->keys[code],
						    MAKE_RDP_SCANCODE(code & 0xff, code & 0x100));
	r->keys[code] = (guint8) down;
}

static void send_mouse(struct sfb_rdp *r, guint flags)
{
	(void) freerdp_input_send_mouse_event(r->instance->context->input, (UINT16) flags,
					      (UINT16) r->mouse_x, (UINT16) r->mouse_y);
}

/* Nothing stays pressed over there. */
static void let_go(struct sfb_rdp *r, gboolean buttons)
{
	for (guint i = 0; i < G_N_ELEMENTS(r->keys); i++) send_key(r, i, FALSE);
	if (!buttons) return;
	for (guint b = PTR_FLAGS_BUTTON1; b <= PTR_FLAGS_BUTTON3; b <<= 1)
		if (r->buttons & b) send_mouse(r, b);
	r->buttons = 0;
}

static void send_input(struct sfb_rdp *r, const struct input *in)
{
	if (in->kind == SFB_INPUT_KEY) {
		guint code = scan_of(in->x);
		if (code) send_key(r, code, in->value != 0);
		return;
	}
	if (in->kind == SFB_INPUT_LET_GO) {
		let_go(r, !in->value);
		return;
	}
	if (!r->width || !r->height) return;
	r->mouse_x = CLAMP(in->x, 0, (int) r->width - 1);
	r->mouse_y = CLAMP(in->y, 0, (int) r->height - 1);
	/* ours is on the screen already; theirs is drawn again when it moves by itself */
	if (r->cursor_placed) r->dirty = TRUE;
	r->cursor_placed = FALSE;
	guint button = 0;
	switch (in->kind) {
	case SFB_INPUT_MOVE: send_mouse(r, PTR_FLAGS_MOVE); return;
	case SFB_INPUT_LEFT: button = PTR_FLAGS_BUTTON1; break;
	case SFB_INPUT_RIGHT: button = PTR_FLAGS_BUTTON2; break;
	case SFB_INPUT_MIDDLE: button = PTR_FLAGS_BUTTON3; break;
	case SFB_INPUT_WHEEL:
	case SFB_INPUT_HWHEEL:   /* nine bits, with the sign */
		send_mouse(r, (in->kind == SFB_INPUT_WHEEL ? PTR_FLAGS_WHEEL : PTR_FLAGS_HWHEEL) |
			   ((guint) CLAMP(in->value, -255, 255) & 0x1ff));
		return;
	default: return;
	}
	if (in->value) r->buttons |= button;
	else if (r->buttons & button) r->buttons &= ~button;
	else return;
	send_mouse(r, button | (in->value ? PTR_FLAGS_DOWN : 0));
}

static void take_inputs(struct sfb_rdp *r)
{
	g_mutex_lock(&r->input_lock);
	GArray *inputs = r->inputs;
	r->inputs = g_array_new(FALSE, FALSE, sizeof(struct input));
	g_mutex_unlock(&r->input_lock);
	for (guint i = 0; i < inputs->len; i++) {
		const struct input *in = &g_array_index(inputs, struct input, i);
		gboolean granted = control_state(r) == SFB_CONTROL_GRANTED;
		if (in->kind != WANT_CONTROL) {
			if (granted) send_input(r, in);
			continue;
		}
		if (!r->known) continue;
		if (in->value) {
			if (granted || r->asked) continue;
			r->asked = TRUE;
			request_control(r, REQUEST_VIEW | REQUEST_INTERACT);
		} else if (granted || r->asked) {
			if (granted) let_go(r, TRUE);
			set_may_control(r, FALSE);   /* SfB does not announce it */
			r->asked = FALSE;
			request_control(r, REQUEST_VIEW);
		}
		tell_control(r, FALSE);
	}
	g_array_unref(inputs);
}

/* ------------------------------------------------------------------ */
/* FreeRDP client (viewer thread)                                      */
/* ------------------------------------------------------------------ */

static int take_socket(rdpContext *context, rdpSettings *settings, const char *host, int port, DWORD timeout)
{
	struct sfb_rdp *r = rdp_of(context);
	(void) settings; (void) host; (void) port; (void) timeout;
	/* one connection only: a redirection or a second attempt gets nothing */
	int fd = r->peer_fd;
	r->peer_fd = -1;
	return fd;
}

static BOOL on_pre_connect(freerdp *instance)
{
	(void) instance;
	return TRUE;
}

static BOOL on_load_channels(freerdp *instance)
{
	/* asked for once the connection begins: what was set before is forgotten */
	rdpSettings *s = instance->context->settings;
	const CHANNEL_DEF control = {
		.name = CONTROL_CHANNEL,
		.options = CHANNEL_OPTION_INITIALIZED | CHANNEL_OPTION_ENCRYPT_RDP | CHANNEL_OPTION_SHOW_PROTOCOL
	};
	return freerdp_settings_set_pointer_array(s, FreeRDP_ChannelDefArray, 0, &control) &&
	       freerdp_settings_set_uint32(s, FreeRDP_ChannelCount, 1);
}

static BOOL on_post_connect(freerdp *instance)
{
	rdpContext *context = instance->context;
	if (!size_ok(freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopWidth),
		     freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopHeight)) ||
	    !gdi_init(instance, PIXEL_FORMAT_BGRX32))
		return FALSE;

	context->update->BeginPaint = on_begin_paint;
	context->update->EndPaint = on_end_paint;
	context->update->DesktopResize = on_resize;

	rdpPointer pointer = { 0 };
	pointer.size = sizeof(struct cursor);
	pointer.New = cursor_new;
	pointer.Free = cursor_free;
	pointer.Set = cursor_set;
	pointer.SetNull = cursor_none;
	pointer.SetDefault = cursor_none;
	pointer.SetPosition = cursor_move;
	graphics_register_pointer(context->graphics, &pointer);
	log_text("rdp: connected");
	return TRUE;
}

static void on_post_disconnect(freerdp *instance)
{
	gdi_free(instance);
}

static gboolean configure(freerdp *instance)
{
	rdpSettings *s = instance->context->settings;
	static const struct { FreeRDP_Settings_Keys_Bool key; BOOL value; } flags[] = {
		/* the call is already encrypted (SRTP); RDP's own old security, as SfB does */
		{ FreeRDP_RdpSecurity, TRUE }, { FreeRDP_UseRdpSecurityLayer, TRUE },
		{ FreeRDP_TlsSecurity, FALSE }, { FreeRDP_NlaSecurity, FALSE },
		{ FreeRDP_ExtSecurity, FALSE }, { FreeRDP_RdstlsSecurity, FALSE },
		{ FreeRDP_AadSecurity, FALSE },
		{ FreeRDP_SoftwareGdi, TRUE }, { FreeRDP_RemoteFxCodec, TRUE },
		{ FreeRDP_NSCodec, TRUE }, { FreeRDP_SurfaceFrameMarkerEnabled, TRUE },
		/* nothing beyond the picture and the control of it */
		{ FreeRDP_SupportGraphicsPipeline, FALSE }, { FreeRDP_SupportDynamicChannels, FALSE },
		{ FreeRDP_SupportMultitransport, FALSE }, { FreeRDP_NetworkAutoDetect, FALSE },
		{ FreeRDP_SupportHeartbeatPdu, FALSE }, { FreeRDP_AutoReconnectionEnabled, FALSE },
		{ FreeRDP_DeviceRedirection, FALSE }, { FreeRDP_RedirectClipboard, FALSE },
		{ FreeRDP_AudioPlayback, FALSE }, { FreeRDP_AudioCapture, FALSE },
		{ FreeRDP_AutoLogonEnabled, FALSE },
		/* before 3.35 the pointer is not moved without it */
		{ FreeRDP_GrabMouse, TRUE },
	};
	for (guint i = 0; i < G_N_ELEMENTS(flags); i++)
		if (!freerdp_settings_set_bool(s, flags[i].key, flags[i].value)) return FALSE;
	return freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32) &&
	       freerdp_settings_set_uint32(s, FreeRDP_DesktopWidth, 1920) &&
	       freerdp_settings_set_uint32(s, FreeRDP_DesktopHeight, 1080) &&
	       freerdp_settings_set_string(s, FreeRDP_ServerHostname, "BizLink") &&
	       freerdp_settings_set_string(s, FreeRDP_Username, "") &&
	       /* not the name of this computer */
	       freerdp_settings_set_string(s, FreeRDP_ClientHostname, "BizLink");
}

static freerdp *viewer_new(struct sfb_rdp *r)
{
	freerdp *instance = freerdp_new();
	if (!instance) return NULL;
	instance->ContextSize = sizeof(struct viewer_context);
	instance->PreConnect = on_pre_connect;
	instance->LoadChannels = on_load_channels;
	instance->PostConnect = on_post_connect;
	instance->PostDisconnect = on_post_disconnect;
	instance->ReceiveChannelData = on_channel_data;
	if (!freerdp_context_new(instance)) {
		freerdp_free(instance);
		return NULL;
	}
	((struct viewer_context *) instance->context)->rdp = r;

	rdpTransportIo io = *freerdp_get_io_callbacks(instance->context);
	io.TCPConnect = take_socket;
	if (!configure(instance) || !freerdp_set_io_callbacks(instance->context, &io)) {
		freerdp_context_free(instance);
		freerdp_free(instance);
		return NULL;
	}
	return instance;
}

static gpointer viewer_main(gpointer data)
{
	struct sfb_rdp *r = data;
	rdpContext *context = r->instance->context;

	if (freerdp_connect(r->instance)) {
		while (!g_atomic_int_get(&r->stopping) && !freerdp_shall_disconnect_context(context)) {
			HANDLE handles[MAXIMUM_WAIT_OBJECTS];
			DWORD n = freerdp_get_event_handles(context, handles, MAXIMUM_WAIT_OBJECTS - 1);
			if (!n) break;
			handles[n++] = r->wake;

			/* paints come in small pieces: at most 30 pictures a second */
			DWORD wait = INFINITE;
			if (r->dirty) {
				gint64 left = r->last_frame + FRAME_INTERVAL_US - g_get_monotonic_time();
				wait = left > 0 ? (DWORD) (left / 1000 + 1) : 0;
			}
			if (WaitForMultipleObjects(n, handles, FALSE, wait) == WAIT_FAILED) break;
			ResetEvent(r->wake);
			if (g_atomic_int_get(&r->stopping)) break;
			if (!freerdp_check_event_handles(context)) break;
			take_inputs(r);
			if (g_atomic_int_compare_and_exchange(&r->refresh, 1, 0)) r->dirty = TRUE;
			if (r->dirty && g_get_monotonic_time() - r->last_frame >= FRAME_INTERVAL_US)
				show_frame(r);
		}
		/* what was painted last, just before the end */
		if (r->dirty && !g_atomic_int_get(&r->stopping)) show_frame(r);
	}
	if (!g_atomic_int_get(&r->stopping)) {
		UINT32 code = freerdp_get_last_error(context);
		log_text("rdp: ended, %s (0x%08x)", freerdp_get_last_error_name(code), code);
	}
	freerdp_disconnect(r->instance);

	guint id = r->id;
	dispatch_async(r->queue, ^{
		struct sfb_rdp *v = viewers ? g_hash_table_lookup(viewers, GUINT_TO_POINTER(id)) : NULL;
		if (v) v->cb.ended(v->ctx, v->shown);
	});
	return NULL;
}

/* ------------------------------------------------------------------ */
/* our end (queue)                                                     */
/* ------------------------------------------------------------------ */

static BOOL on_log(const wLogMessage *message)
{
	log_text("rdp: %s", message->TextString);
	return TRUE;
}

void sfb_rdp_init(void)
{
	static dispatch_once_t once;
	dispatch_once(&once, ^{
		viewers = g_hash_table_new(NULL, NULL);
		/* FreeRDP's own messages go to our log, not to the terminal */
		wLog *root = WLog_GetRoot();
		static wLogCallbacks callbacks = { .message = on_log };
		if (WLog_SetLogAppenderType(root, WLOG_APPENDER_CALLBACK))
			(void) WLog_ConfigureAppender(WLog_GetLogAppender(root), "callbacks", &callbacks);
		(void) WLog_SetLogLevel(root, WLOG_WARN);
	});
}

struct sfb_rdp *sfb_rdp_start(dispatch_queue_t queue, const struct sfb_rdp_callbacks *cb, void *ctx)
{
	sfb_rdp_init();
	struct sfb_rdp *r = g_new0(struct sfb_rdp, 1);
	r->wake = CreateEvent(NULL, TRUE, FALSE, NULL);
	r->instance = r->wake ? viewer_new(r) : NULL;
	r->pipe = r->instance ? sfb_pipe_open(queue, SOCKET_BUFFER, cb->output, ctx, &r->peer_fd) : NULL;
	if (!r->pipe) {
		if (r->instance) {
			freerdp_context_free(r->instance);
			freerdp_free(r->instance);
		}
		if (r->wake) CloseHandle(r->wake);
		g_free(r);
		return NULL;
	}
	r->id = next_id++;
	r->queue = queue;
	r->cb = *cb;
	r->ctx = ctx;
	r->orders = g_byte_array_new();
	r->inputs = g_array_new(FALSE, FALSE, sizeof(struct input));
	g_mutex_init(&r->input_lock);
	g_hash_table_insert(viewers, GUINT_TO_POINTER(r->id), r);
	r->thread = g_thread_new("rdp-viewer", viewer_main, r);
	return r;
}

void sfb_rdp_input(struct sfb_rdp *r, const guint8 *data, gsize len)
{
	sfb_pipe_write(r->pipe, data, len);
}

void sfb_rdp_refresh(struct sfb_rdp *r)
{
	g_atomic_int_set(&r->refresh, 1);
	SetEvent(r->wake);
}

static void push_input(struct sfb_rdp *r, struct input in)
{
	g_mutex_lock(&r->input_lock);
	struct input *last = r->inputs->len ? &g_array_index(r->inputs, struct input, r->inputs->len - 1) : NULL;
	if (last && last->kind == SFB_INPUT_MOVE && in.kind == SFB_INPUT_MOVE) *last = in;
	else if (r->inputs->len < MAX_INPUTS) g_array_append_val(r->inputs, in);
	g_mutex_unlock(&r->input_lock);
	SetEvent(r->wake);
}

void sfb_rdp_control(struct sfb_rdp *r, gboolean want)
{
	push_input(r, (struct input) { .kind = WANT_CONTROL, .value = want });
}

void sfb_rdp_user_input(struct sfb_rdp *r, int kind, int x, int y, int value)
{
	if (kind >= SFB_INPUT_MOVE && kind <= SFB_INPUT_LET_GO)
		push_input(r, (struct input) { kind, x, y, value });
}

void sfb_rdp_stop(struct sfb_rdp *r)
{
	if (!r) return;
	g_hash_table_remove(viewers, GUINT_TO_POINTER(r->id));
	g_atomic_int_set(&r->stopping, 1);
	SetEvent(r->wake);
	/* not freerdp_abort_connect_context(): it also writes to the connection, which the
	 * thread may be freeing by now. Nobody would read that message anyway. */
	SetEvent(freerdp_abort_event(r->instance->context));
	sfb_pipe_shutdown(r->pipe);
	g_thread_join(r->thread);
	sfb_pipe_close(r->pipe);

	freerdp_context_free(r->instance);
	freerdp_free(r->instance);
	if (r->peer_fd >= 0) sfb_pipe_close_peer(r->peer_fd);
	CloseHandle(r->wake);
	g_byte_array_unref(r->orders);
	g_array_unref(r->inputs);
	g_mutex_clear(&r->input_lock);
	g_free(r->out);
	g_free(r);
}
#endif /* SFB_RDP */
