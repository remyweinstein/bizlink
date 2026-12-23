/* Our screen over RDP (sfb-share.c) seen by our own viewer (sfb-rdp.c): the picture as
 * different viewers take it, a slow line, a changed size, the control. GPLv2+.
 * ShareTest rfx|exact|deep16|slow|control|garbage|stop */
#include <freerdp/freerdp.h>
#include <freerdp/transport_io.h>

static const char *mode;
static BOOL tweak(rdpSettings *s);
static volatile int channel_flags;
/* the viewer's own settings, changed at the last moment */
#define freerdp_set_io_callbacks(context, io) (tweak((context)->settings) && (freerdp_set_io_callbacks)(context, io))
#include "../../Sources/CSipe/backend/sfb-rdp.c"
#include "sfb-share.h"

#define VIEWER_NAME "sip:anna@example.org;opaque=user:epid:AbCdEfGhIjKlMnOpQrStUvAA;gruu"
static volatile gint filters, introduced, wrong, right_pictures;

/* a real SfB asks with flags 0xa and four bytes more, which must come back */
static const BYTE mark[] = { 0xa0, 0x7c, 0xd7, 0x1a };
static volatile gint answers;
static BOOL (*send_plain)(freerdp *instance, UINT16 channel, const BYTE *data, size_t len);
static BOOL send_marked(freerdp *instance, UINT16 channel, const BYTE *data, size_t len)
{
	BYTE order[14];
	if (len != 10 || data[0] != 9) return send_plain(instance, channel, data, len);
	memcpy(order, data, 10);
	memcpy(order + 10, mark, 4);
	order[2] = 14;
	if (order[4] == 3) order[4] = 0xa;
	return send_plain(instance, channel, order, sizeof order);
}

/* as a Windows viewer: a second channel, that of [MS-RA] */
static BOOL load_channels(freerdp *instance)
{
	const CHANNEL_DEF session = { .name = "remdesk", .options = CHANNEL_OPTION_INITIALIZED | CHANNEL_OPTION_COMPRESS_RDP };
	rdpSettings *s = instance->context->settings;
	return on_load_channels(instance) &&
	       freerdp_settings_set_pointer_array(s, FreeRDP_ChannelDefArray, 1, &session) &&
	       freerdp_settings_set_uint32(s, FreeRDP_ChannelCount, 2);
}

static BOOL count_flags(freerdp *instance, UINT16 channel, const BYTE *data, size_t len, UINT32 flags, size_t total)
{
	if (channel != freerdp_channels_get_id_by_name(instance, "encomsp")) {
		g_atomic_int_inc(&wrong);
		return TRUE;
	}
	/* before the first picture, or a slow line keeps it from the viewer for long */
	if (g_atomic_int_get(&right_pictures) && g_atomic_int_get(&introduced) < 4) g_atomic_int_inc(&wrong);
	if (len == 5 && introduced == 1 && !memcmp(data, "\1\0\5\0\0", 5)) g_atomic_int_inc(&filters);
	g_atomic_int_set(&channel_flags, (int) flags);
	if (data[0] == 13) g_atomic_int_inc(len == 18 && data[2] == 18 && !memcmp(data + 14, mark, 4) ? &answers : &wrong);
	if (len > 18 && data[0] == 8) {
		static const BYTE group[] = { 0x7d, 0x06, 0x81, 0xe0 };
		gboolean ok = !memcmp(data + 8, group, 4) && data[14] == strlen(VIEWER_NAME) && len == 16 + 2 * strlen(VIEWER_NAME);
		for (gsize i = 0; ok && i < strlen(VIEWER_NAME); i++) ok = data[16 + 2 * i] == VIEWER_NAME[i] && !data[17 + 2 * i];
		/* what a real SfB says, and in this order */
		static const BYTE order[] = { 5, 1, 1, 9 };
		if (introduced < 4 && data[12] != order[introduced]) ok = FALSE;
		if (!introduced) {                  /* what nobody has asked for is not minded */
			UINT16 other = freerdp_channels_get_id_by_name(instance, "remdesk");
			if (other) (void) instance->SendChannelData(instance, other, data, len);
		}
		g_atomic_int_inc(ok ? &introduced : &wrong);
	}
	return on_channel_data(instance, channel, data, len, flags, total);
}

#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef SFB_PORTABLE
#include "test-queue.h"
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static dispatch_queue_t queue;
static struct sfb_share_picture *picture;
static struct sfb_share *share;
static struct sfb_rdp *viewer;
static volatile gint viewer_gone, tolerance, sizes;
static gboolean slow;
static gsize carried, waiting, most_waiting;
static GByteArray *held;

static BOOL tweak(rdpSettings *s)
{
	if (!strcmp(mode, "rfx") || !strcmp(mode, "slow")) return TRUE;
	return freerdp_settings_set_bool(s, FreeRDP_RemoteFxCodec, FALSE) &&
	       freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, !strcmp(mode, "deep16") ? 16 : 32);
}

static GMutex lock;
static guint8 *drawn;
static guint W, H;

/* text on the left, something like a photo on the right */
static void draw(guint w, guint h, guint step)
{
	g_mutex_lock(&lock);
	g_free(drawn);
	drawn = g_malloc((gsize) w * h * 4);
	W = w; H = h;
	for (guint y = 0; y < h; y++)
		for (guint x = 0; x < w; x++) {
			guint8 *p = drawn + ((gsize) y * w + x) * 4;
			if (x < w / 2) p[0] = p[1] = p[2] = (x / 3 + y / 5 + step) % 4 ? 255 : 0;
			else {
				p[0] = (guint8) (x + step * 8); p[1] = (guint8) (y + (x * y) / 97 % 23); p[2] = (guint8) (x / 2 + y / 2);
			}
			p[3] = 0;
		}
	sfb_share_picture_set(picture, drawn, (gsize) w * 4, w, h);
	g_mutex_unlock(&lock);
	dispatch_sync(queue, ^{ if (share) sfb_share_changed(share); });
}

/* ---- the two ends, on one queue ---- */

static gboolean to_viewer(void *ctx, const guint8 *data, gsize len)
{
	(void) ctx;
	carried += len;
	if (!slow) {
		if (viewer) sfb_rdp_input(viewer, data, len);
		return TRUE;
	}
	g_byte_array_append(held, data, (guint) len);
	waiting = held->len;
	most_waiting = MAX(most_waiting, waiting);
	if (held->len > len) return FALSE;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_MSEC), queue, ^{
		if (viewer) sfb_rdp_input(viewer, held->data, held->len);
		g_byte_array_set_size(held, 0);
		if (share) sfb_share_resume(share);
	});
	return FALSE;
}

static gboolean to_share(void *ctx, const guint8 *data, gsize len)
{
	(void) ctx;
	if (share) sfb_share_input(share, data, len);
	return TRUE;
}

static void frame(void *ctx, const guint8 *px, gsize len, guint w, guint h)
{
	(void) ctx;
	g_mutex_lock(&lock);
	gboolean ok = drawn && w == W && h == H && len == (gsize) w * h * 4;
	guint64 sum = 0;
	for (gsize i = 0; ok && i < len; i++) {
		if (i % 4 == 3) continue;
		int d = abs((int) px[i] - (int) drawn[i]);
		sum += (guint) d;
		if (!tolerance && d) ok = FALSE;
	}
	if (ok && sum > (guint64) tolerance * len) ok = FALSE;
	g_mutex_unlock(&lock);
	if (ok) g_atomic_int_inc(&right_pictures);
	g_atomic_int_set(&sizes, (gint) (w << 16 | h));
}

static void viewer_over(void *ctx, gboolean shown)
{
	(void) ctx; (void) shown;
	sfb_rdp_stop(viewer);
	viewer = NULL;
	g_atomic_int_inc(&viewer_gone);
}

static volatile gint share_gone;
static void share_over(void *ctx, gboolean shown)
{
	(void) ctx;
	sfb_share_stop(share);
	share = NULL;
	g_atomic_int_set(&share_gone, 1 + shown);
}

static GString *told, *done;
static GMutex told_lock;

static void note(GString *to, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	g_mutex_lock(&told_lock);
	g_string_append_vprintf(to, fmt, ap);
	g_mutex_unlock(&told_lock);
	va_end(ap);
}

static void viewer_control(void *ctx, int state, guint w, guint h) { (void) ctx; (void) w; (void) h; note(told, "v%d ", state); }
static void share_control(void *ctx, int state) { (void) ctx; note(told, "s%d ", state); }
static void share_input(void *ctx, int kind, int x, int y, int value) { (void) ctx; note(done, "%d:%d,%d,%d ", kind, x, y, value); }

/* everything told since the last time, in any order between the two ends */
static void expect(GString *text, const char *ours, const char *theirs)
{
	gchar *seen = NULL;
	for (int i = 0; i < 100; i++) {
		usleep(30000);
		GString *a = g_string_new(""), *b = g_string_new("");
		g_mutex_lock(&told_lock);
		g_free(seen);
		seen = g_strdup(text->str);
		gchar **words = g_strsplit(text->str, " ", -1);
		for (gchar **w = words; *w; w++)
			if (**w) g_string_append_printf(theirs && **w == 'v' ? b : a, "%s ", *w);
		gboolean ok = g_str_equal(a->str, ours) && (!theirs || g_str_equal(b->str, theirs));
		if (ok) g_string_truncate(text, 0);
		g_mutex_unlock(&told_lock);
		g_strfreev(words);
		g_string_free(a, TRUE);
		g_string_free(b, TRUE);
		if (ok) { g_free(seen); return; }
	}
	fprintf(stderr, "wanted \"%s\" \"%s\", got \"%s\"\n", ours, theirs ? theirs : "", seen);
	exit(1);
}

static void wait_right(void)
{
	g_atomic_int_set(&right_pictures, 0);
	dispatch_sync(queue, ^{ if (viewer) sfb_rdp_refresh(viewer); });
	for (int i = 0; i < 800 && !g_atomic_int_get(&right_pictures); i++) {
		usleep(10000);
		if (i % 20 == 19) dispatch_sync(queue, ^{ if (viewer) sfb_rdp_refresh(viewer); });
	}
	if (!right_pictures) fprintf(stderr, "no right picture, the last is %dx%d, %zu bytes\n", sizes >> 16, sizes & 0xffff, (size_t) carried);
	CHECK(right_pictures);
}

/* a key of this system: its code on a Mac, else that of a PC */
#ifdef SFB_PORTABLE
#define K(mac, pc) (pc)
#else
#define K(mac, pc) (mac)
#endif

static void on_queue(void (^block)(void)) { dispatch_sync(queue, block); }
static void input(int kind, int x, int y, int value) { on_queue(^{ sfb_rdp_user_input(viewer, kind, x, y, value); }); }
static void want(gboolean yes) { on_queue(^{ sfb_rdp_control(viewer, yes); }); }
static void allow(gboolean yes) { on_queue(^{ sfb_share_control(share, yes); }); }

static void check_control(void)
{
	expect(told, "s1 ", "v1 ");
	CHECK(g_atomic_int_get(&channel_flags) == (CHANNEL_FLAG_FIRST | CHANNEL_FLAG_LAST | CHANNEL_FLAG_SHOW_PROTOCOL));
	CHECK(filters == 1 && introduced == 4 && !wrong);
	allow(TRUE);                      /* nobody has asked */
	input(SFB_INPUT_LEFT, 3, 3, 1);
	want(TRUE);
	expect(told, "s2 ", "v2 ");
	allow(FALSE);
	expect(told, "s1 ", "v4 ");
	want(TRUE);
	expect(told, "s2 ", "v2 ");
	want(FALSE);                      /* thought better of it */
	expect(told, "s1 ", "v1 ");
	allow(TRUE);                      /* too late */
	usleep(200000);
	expect(told, "", "");
	want(TRUE);
	expect(told, "s2 ", "v2 ");
	expect(done, "", NULL);           /* nothing was done to the screen so far */
	allow(TRUE);
	expect(told, "s3 ", "v3 ");
	input(SFB_INPUT_MOVE, 100, 50, 0);
	expect(done, "0:100,50,0 ", NULL);
	input(SFB_INPUT_LEFT, 101, 50, 1);
	input(SFB_INPUT_LEFT, 102, 51, 0);
	input(SFB_INPUT_RIGHT, 5, 6, 1);
	input(SFB_INPUT_RIGHT, 5, 6, 0);
	input(SFB_INPUT_WHEEL, 5, 6, 120);
	input(SFB_INPUT_WHEEL, 5, 6, -120);
	expect(done, "1:101,50,1 1:102,51,0 2:5,6,1 2:5,6,0 4:5,6,120 4:5,6,-120 ", NULL);
	input(SFB_INPUT_KEY, K(0x37, 0x1d), 0, 1); /* Command and C, an arrow */
	input(SFB_INPUT_KEY, K(0x08, 0x2e), 0, 1);
	input(SFB_INPUT_KEY, K(0x08, 0x2e), 0, 0);
	input(SFB_INPUT_KEY, K(0x37, 0x1d), 0, 0);
	input(SFB_INPUT_KEY, K(0x7b, 0x14b), 0, 1);
	input(SFB_INPUT_KEY, K(0x7b, 0x14b), 0, 0);
	expect(done, K("6:55,0,1 6:8,0,1 6:8,0,0 6:55,0,0 6:123,0,1 6:123,0,0 ",
		       "6:29,0,1 6:46,0,1 6:46,0,0 6:29,0,0 6:331,0,1 6:331,0,0 "), NULL);
	allow(FALSE);                     /* taken back */
	expect(done, "7:0,0,0 ", NULL);
	input(SFB_INPUT_LEFT, 1, 1, 1);
	usleep(200000);
	expect(done, "", NULL);
	g_mutex_lock(&told_lock);
	CHECK(strstr(told->str, "s1 "));
	CHECK(!strstr(told->str, "s3"));
	g_string_truncate(told, 0);
	g_mutex_unlock(&told_lock);
	want(TRUE);
	usleep(200000);
	allow(TRUE);
	expect(told, "s2 s3 ", "v2 v3 ");
	want(FALSE);                      /* given back */
	expect(told, "s1 ", "v1 ");
	expect(done, "7:0,0,0 ", NULL);
	CHECK(answers == 6 && !wrong);
}

int main(int argc, char **argv)
{
	CHECK(argc == 2);
	mode = argv[1];
	static const struct sfb_rdp_callbacks view_cb = { to_share, frame, viewer_over, viewer_control };
	static const struct sfb_share_callbacks show_cb = { to_viewer, share_control, share_input, share_over };
	signal(SIGPIPE, SIG_IGN);
	queue = dispatch_queue_create("test", DISPATCH_QUEUE_SERIAL);
	picture = sfb_share_picture_new();
	told = g_string_new("");
	done = g_string_new("");
	held = g_byte_array_new();
	CHECK(!sfb_share_picture_ready(picture));
	draw(1000, 600, 0);
	CHECK(sfb_share_picture_ready(picture));
	tolerance = !strcmp(mode, "rfx") || !strcmp(mode, "slow") ? 6 : !strcmp(mode, "deep16") ? 5 : 0;
	slow = !strcmp(mode, "slow");

	if (!strcmp(mode, "stop")) {
		for (int i = 0; i < 40; i++) {
			on_queue(^{ share = sfb_share_open(queue, picture, VIEWER_NAME, &show_cb, NULL); });
			CHECK(share);
			if (i % 2) on_queue(^{ viewer = sfb_rdp_start(queue, &view_cb, NULL); });
			usleep((useconds_t) (i * 3000));
			on_queue(^{ sfb_share_stop(share); share = NULL; });
			on_queue(^{ sfb_rdp_stop(viewer); viewer = NULL; });
		}
		usleep(200000);
		CHECK(!share_gone);
		int fd = open("/dev/null", O_RDONLY);
		CHECK(fd >= 0 && fd < 30);
		return 0;
	}
	on_queue(^{ share = sfb_share_open(queue, picture, VIEWER_NAME, &show_cb, NULL); });
	CHECK(share);
	if (!strcmp(mode, "garbage")) {
		on_queue(^{
			guint8 junk[5000];
			for (guint i = 0; i < sizeof junk; i++) junk[i] = (guint8) (i * 7 + 1);
			sfb_share_input(share, junk, sizeof junk);
		});
		for (int i = 0; i < 500 && !share_gone; i++) usleep(10000);
		CHECK(share_gone == 1);
		return 0;
	}
	on_queue(^{
		viewer = sfb_rdp_start(queue, &view_cb, NULL);   /* connects once this block is over */
		viewer->instance->ReceiveChannelData = count_flags;
		if (!strcmp(mode, "control")) {
			viewer->instance->LoadChannels = load_channels;
			send_plain = viewer->instance->SendChannelData;
			viewer->instance->SendChannelData = send_marked;
		}
	});
	wait_right();
	if (!strcmp(mode, "control")) {
		check_control();
	} else {
		gsize whole = carried;
		draw(1000, 600, 1);
		wait_right();
		/* a still screen costs nothing, a small change little */
		usleep(300000);
		__block gsize before;
		on_queue(^{ before = carried; });
		usleep(300000);
		draw(1000, 600, 1);
		usleep(300000);
		on_queue(^{ CHECK(carried == before); });
		g_mutex_lock(&lock);
		memset(drawn + (300 * 1000 + 20) * 4, 0x80, 40);
		sfb_share_picture_set(picture, drawn, 4000, W, H);
		g_mutex_unlock(&lock);
		on_queue(^{ sfb_share_changed(share); });
		wait_right();
		on_queue(^{ CHECK(carried > before && carried - before < 9000); });
		/* faster than it can be sent: the newest one comes through */
		for (guint i = 2; i < 60; i++) { draw(1000, 600, i); usleep(5000); }
		wait_right();
		/* sizes that are no multiple of anything */
		draw(1001, 603, 3);
		wait_right();
		draw(1920, 1072, 4);
		wait_right();
		printf("%s: %zu KB for the first picture, %zu KB in all, at most %zu waiting\n", mode,
		       (size_t) whole / 1024, (size_t) carried / 1024, (size_t) most_waiting);
		CHECK(most_waiting < 16384);
	}
	/* the viewer goes */
	on_queue(^{ sfb_rdp_stop(viewer); viewer = NULL; sfb_share_input(share, (const guint8 *) "\x03\x00\x00\x09\x02\xf0\x80\x21\x80", 9); });
	for (int i = 0; i < 500 && !share_gone; i++) usleep(10000);
	CHECK(share_gone == 2);
	return 0;
}
