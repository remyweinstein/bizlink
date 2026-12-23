/* The viewer of a screen shared over RDP (sfb-rdp.c) against an RDP server made
 * here: the picture, the pointer, a changed size, the end. GPLv2+.
 * RdpTest plain|encrypted|control|garbage|stop [log] */
#include "csipe.h"
#include "sfb-rdp.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <winpr/wlog.h>

#ifdef SFB_PORTABLE
#include "test-queue.h"
#endif

#include "RdpTestServer.h"

#define CHUNK 1200   /* as x-data packets carry it */

static dispatch_queue_t queue;
static struct sfb_rdp *viewer;
static int wire;                       /* our end of the server's socket */
static dispatch_semaphore_t good, over;
static volatile gint ended_shown = -1, frames;

/* ---- what the call does ---- */

static GMutex seen_lock;
static char seen[200] = "nothing";   /* the last picture, for a failed test */

static gboolean output(void *ctx, const guint8 *data, gsize len)
{
	(void) ctx;
	while (len) {
		ssize_t n = write(wire, data, len);
		if (n <= 0) return TRUE;
		data += n; len -= (gsize) n;
	}
	return TRUE;
}

static void frame(void *ctx, const guint8 *px, gsize len, guint w, guint h)
{
	(void) ctx;
	g_atomic_int_inc(&frames);
	const guint8 *a = px + (10 * w + 10) * 4, *b = px + ((gsize) (h - 10) * w + w - 10) * 4, *c = px + (194 * w + 96) * 4;
	g_mutex_lock(&seen_lock);
	snprintf(seen, sizeof seen, "%ux%u, left %u,%u,%u right %u,%u,%u pointer %u,%u,%u", w, h,
		 a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2]);
	g_mutex_unlock(&seen_lock);
	if (picture_right(px, len, w, h))
		dispatch_semaphore_signal(good);
}

static void ended(void *ctx, gboolean shown)
{
	(void) ctx;
	ended_shown = shown;
	sfb_rdp_stop(viewer);   /* as the call does */
	viewer = NULL;
	dispatch_semaphore_signal(over);
}

static GString *states;   /* what the user is told about the control */
static GMutex states_lock;

static void control(void *ctx, int state, guint w, guint h)
{
	(void) ctx;
	g_mutex_lock(&states_lock);
	if (!states) states = g_string_new("");
	g_string_append_printf(states, "%d:%ux%u ", state, w, h);
	g_mutex_unlock(&states_lock);
}

/* what has come since the last time, once it is what it has to be */
static gboolean came(GMutex *lock, GString **text, const char *want)
{
	for (int i = 0; i < 100; i++) {
		usleep(30000);
		g_mutex_lock(lock);
		gboolean ok = *text && g_str_equal((*text)->str, want);
		if (ok) g_string_truncate(*text, 0);
		g_mutex_unlock(lock);
		if (ok) return TRUE;
	}
	fprintf(stderr, "wanted \"%s\", got \"%s\"\n", want, *text ? (*text)->str : "");
	return FALSE;
}
#define STATE(want) CHECK(came(&states_lock, &states, want))
#define HEARD(want) CHECK(came(&heard_lock, &heard, want))

/* a key of this system: its code on a Mac, else that of a PC */
#ifdef SFB_PORTABLE
#define K(mac, pc) (pc)
#else
#define K(mac, pc) (mac)
#endif

static void say(int what)
{
	g_atomic_int_set(&to_tell, what);
	while (g_atomic_int_get(&to_tell)) usleep(1000);
}

static void user(int kind, int x, int y, int value)
{
	dispatch_sync(queue, ^{ sfb_rdp_user_input(viewer, kind, x, y, value); });
}

static void want_control(gboolean want)
{
	dispatch_sync(queue, ^{ sfb_rdp_control(viewer, want); });
}

static void check_control(void)
{
	want_control(TRUE);                    /* nobody to ask yet */
	say(TELL_RUBBISH);
	say(TELL_VIEW);
	STATE("1:1000x600 ");
	user(SFB_INPUT_LEFT, 5, 5, 1);         /* not ours to press */
	user(SFB_INPUT_KEY, 0, 0, 1);
	want_control(TRUE);
	STATE("2:1000x600 ");
	HEARD("ask3 ");
	say(TELL_REFUSE);
	STATE("4:1000x600 ");
	say(TELL_REFUSE);                      /* not asked: not said again */
	want_control(TRUE);
	STATE("2:1000x600 ");
	want_control(FALSE);                   /* thought better of it */
	STATE("1:1000x600 ");
	HEARD("ask3 ask1 ");
	want_control(TRUE);
	STATE("2:1000x600 ");
	say(TELL_CONTROL);
	STATE("3:1000x600 ");
	user(SFB_INPUT_MOVE, 10, 20, 0);
	HEARD("ask3 m800@10,20 ");
	user(SFB_INPUT_LEFT, 11, 20, 1);
	user(SFB_INPUT_LEFT, 5000, -3, 0);     /* kept on the screen */
	user(SFB_INPUT_LEFT, 1, 1, 0);         /* is up already */
	user(SFB_INPUT_WHEEL, 11, 20, 120);
	user(SFB_INPUT_WHEEL, 11, 20, -120);
	HEARD("m9000@11,20 m1000@999,0 m278@11,20 m388@11,20 ");
	user(SFB_INPUT_KEY, K(0x37, 0x1d), 0, 1);       /* Command and C */
	user(SFB_INPUT_KEY, K(0x08, 0x2e), 0, 1);
	user(SFB_INPUT_KEY, K(0x08, 0x2e), 0, 1);       /* held: the short form of a message does not tell */
	user(SFB_INPUT_KEY, K(0x08, 0x2e), 0, 0);
	user(SFB_INPUT_KEY, K(0x37, 0x1d), 0, 0);
	user(SFB_INPUT_KEY, K(0x7b, 0x14b), 0, 1);       /* the left arrow */
	user(SFB_INPUT_KEY, K(0x7b, 0x14b), 0, 0);
	user(SFB_INPUT_KEY, K(0x3f, 0), 0, 1);       /* no such key over there */
	user(SFB_INPUT_KEY, 4000, 0, 1);
	user(SFB_INPUT_KEY, -1, 0, 1);
	HEARD("k1d+ k2e+ k2e+ k2e- k1d- k4bx+ k4bx- ");
	user(SFB_INPUT_KEY, K(0x38, 0x2a), 0, 1);
	user(SFB_INPUT_RIGHT, 3, 4, 1);
	user(SFB_INPUT_LET_GO, 0, 0, 1);
	user(SFB_INPUT_KEY, K(0x38, 0x2a), 0, 1);
	want_control(FALSE);                   /* nothing stays pressed */
	user(SFB_INPUT_MOVE, 1, 2, 0);
	STATE("1:1000x600 ");
	HEARD("k2a+ ma000@3,4 k2a- k2a+ k2a- m2000@3,4 ask1 ");
	want_control(TRUE);                    /* asked again: it was given back */
	STATE("2:1000x600 ");
	HEARD("ask3 ");
	say(TELL_PENDING);
	say(TELL_DECLINED);
	STATE("4:1000x600 ");
	say(TELL_CONTROL);                     /* given unasked */
	STATE("3:1000x600 ");
	user(SFB_INPUT_MOVE, 1, 2, 0);
	HEARD("m800@1,2 ");
	say(TELL_GONE);
	STATE("0:1000x600 ");
	user(SFB_INPUT_MOVE, 1, 2, 0);
	say(TELL_VIEW);                        /* and the size goes with it */
	STATE("1:1000x600 ");
	g_atomic_int_set(&resize, 1);
	STATE("1:800x500 ");
	want_control(TRUE);
	HEARD("ask3 ");
	STATE("2:800x500 ");
}

static gpointer pump(gpointer data)
{
	(void) data;
	guint8 *buf = g_malloc(CHUNK);
	ssize_t n;
	while ((n = read(wire, buf, CHUNK)) > 0) {
		dispatch_sync(queue, ^{ if (viewer) sfb_rdp_input(viewer, buf, (gsize) n); });
	}
	return NULL;
}

static gboolean wait_for(dispatch_semaphore_t s)
{
	if (dispatch_semaphore_wait(s, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0) return TRUE;
	g_mutex_lock(&seen_lock);
	fprintf(stderr, "%d pictures, the last: %s\n", frames, seen);
	g_mutex_unlock(&seen_lock);
	return FALSE;
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "plain";
	static const struct sfb_rdp_callbacks cb = { output, frame, ended, control };
	signal(SIGPIPE, SIG_IGN);
	queue = dispatch_queue_create("test", DISPATCH_QUEUE_SERIAL);
	good = dispatch_semaphore_create(0);
	over = dispatch_semaphore_create(0);
	encrypted = !strcmp(mode, "encrypted");

	int fds[2];
	CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
	wire = fds[0];

	if (!strcmp(mode, "stop")) {   /* while connecting: nobody answers */
		for (int i = 0; i < 50; i++) {
			dispatch_sync(queue, ^{ viewer = sfb_rdp_start(queue, &cb, NULL); });
			CHECK(viewer);
			usleep((useconds_t) (i * 1000));
			dispatch_sync(queue, ^{ sfb_rdp_stop(viewer); viewer = NULL; });
		}
		usleep(200000);
		CHECK(ended_shown == -1);
		/* the descriptors are given back */
		int fd = open("/dev/null", O_RDONLY);
		CHECK(fd >= 0 && fd < 30);
		return 0;
	}

	GThread *server = NULL;
	if (strcmp(mode, "garbage")) server = g_thread_new("server", server_main, GINT_TO_POINTER(fds[1]));
	dispatch_sync(queue, ^{ viewer = sfb_rdp_start(queue, &cb, NULL); });
	CHECK(viewer);
	if (argc > 2) {   /* before the first byte is carried */
		WLog_SetLogAppenderType(WLog_GetRoot(), WLOG_APPENDER_CONSOLE);
		WLog_SetLogLevel(WLog_GetRoot(), WLOG_DEBUG);
	}
	g_thread_new("pump", pump, NULL);

	if (!server) {
		guint8 junk[5000];
		for (guint i = 0; i < sizeof junk; i++) junk[i] = (guint8) (i * 7 + 1);
		CHECK(write(fds[1], junk, sizeof junk) == sizeof junk);
		CHECK(wait_for(over));
		CHECK(ended_shown == 0);
		return 0;
	}

	CHECK(wait_for(good));
	if (!strcmp(mode, "control")) {
		check_control();
		g_atomic_int_set(&close_server, 1);
		g_thread_join(server);
		CHECK(wait_for(over));
		return 0;
	}
	/* a still picture is given again when asked for */
	usleep(300000);
	while (dispatch_semaphore_wait(good, DISPATCH_TIME_NOW) == 0) ;
	dispatch_sync(queue, ^{ sfb_rdp_refresh(viewer); });
	CHECK(wait_for(good));
	/* the shared window changes its size */
	g_atomic_int_set(&small, 1);
	while (g_atomic_int_get(&small)) usleep(1000);
	usleep(500000);
	g_atomic_int_set(&resize, 1);
	while (W != 800) usleep(1000);
	while (dispatch_semaphore_wait(good, DISPATCH_TIME_NOW) == 0) ;
	CHECK(wait_for(good));
	/* the other side stops */
	g_atomic_int_set(&close_server, 1);
	g_thread_join(server);
	CHECK(wait_for(over));
	CHECK(ended_shown == 1);
	printf("%s: %d pictures\n", mode, frames);
	return 0;
}
