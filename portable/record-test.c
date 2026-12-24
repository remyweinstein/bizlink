/* The recording of a call: both sides on one time line, a WAV that can be read. GPLv2+. */
#include "sfb-record.h"

#include <glib/gstdio.h>
#include <string.h>

static gint64 fake;   /* us; read by the writer too */
static GMutex guard;
static gint64 test_clock(void)
{
	g_mutex_lock(&guard);
	gint64 t = fake;
	g_mutex_unlock(&guard);
	return t;
}
static void pass(int ms)
{
	g_mutex_lock(&guard);
	fake += ms * 1000;
	g_mutex_unlock(&guard);
}

static void feed(struct sfb_record *r, int side, int16_t value, unsigned rate)
{
	int16_t pcm[320];
	for (int i = 0; i < 320; i++) pcm[i] = value;
	sfb_record_feed(r, side, pcm, rate / 50, rate);
}

static guint32 get32(const gchar *p)
{
	const guint8 *b = (const guint8 *) p;
	return b[0] | b[1] << 8 | b[2] << 16 | (guint32) b[3] << 24;
}

/* the sample of a side at a moment of the recording */
static int at(const gchar *wav, int side, int ms)
{
	const guint8 *p = (const guint8 *) wav + 44 + ms * 16 * 4 + side * 2;
	return (int16_t) (p[0] | p[1] << 8);
}

int main(void)
{
	gchar *dir = g_dir_make_tmp("bizlink-record-XXXXXX", NULL), *err = NULL, *wav;
	gsize size;
	gchar *path = g_build_filename(dir, "call.wav", NULL);

	struct sfb_record *r = sfb_record_open(path, test_clock, NULL, NULL, &err);
	g_assert_nonnull(r);
	/* 0-2 s: we speak at 16 kHz, they at 8 kHz */
	for (int i = 0; i < 100; i++) {
		pass(20);
		feed(r, SFB_RECORD_US, 1000, 16000);
		feed(r, SFB_RECORD_THEM, -2000, 8000);
	}
	/* 2-5 s: only we; 5-10 s: hold, nothing comes; let the writer see some of it */
	for (int i = 0; i < 150; i++) { pass(20); feed(r, SFB_RECORD_US, 1000, 16000); }
	g_usleep(600000);
	pass(5000);
	g_usleep(600000);
	/* 10-11 s: both again */
	for (int i = 0; i < 50; i++) {
		pass(20);
		feed(r, SFB_RECORD_US, 3000, 16000);
		feed(r, SFB_RECORD_THEM, -4000, 8000);
	}
	/* a stall of the network, then 2 s of sound at once: no more than half a second ahead */
	for (int i = 0; i < 100; i++) feed(r, SFB_RECORD_THEM, -4000, 8000);
	g_assert_true(sfb_record_close(r));

	g_assert_true(g_file_get_contents(path, &wav, &size, NULL));
	g_assert_cmpint(memcmp(wav, "RIFF", 4), ==, 0);
	g_assert_cmpuint(get32(wav + 4), ==, size - 8);
	g_assert_cmpuint(get32(wav + 24), ==, 16000);
	g_assert_cmpuint(get32(wav + 40), ==, size - 44);
	g_assert_cmpuint(size, >=, 44 + 11 * 64000);
	g_assert_cmpuint(size, <=, 44 + 11 * 64000 + 34000);
	static const int expected[][3] = {   /* ms, we, they */
		{1000, 1000, -2000}, {3000, 1000, 0}, {4900, 1000, 0}, {7000, 0, 0},
		{9900, 0, 0}, {10500, 3000, -4000}, {10990, 3000, -4000}, {11200, 0, -4000},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(expected); i++) {
		g_assert_cmpint(at(wav, SFB_RECORD_US, expected[i][0]), ==, expected[i][1]);
		g_assert_cmpint(at(wav, SFB_RECORD_THEM, expected[i][0]), ==, expected[i][2]);
	}
	g_free(wav);
#ifndef _WIN32
	GStatBuf st;
	g_assert_cmpint(g_stat(path, &st), ==, 0);
	g_assert_cmpint(st.st_mode & 0777, ==, 0600);
#endif
	/* another recording is never written over */
	g_assert_null(sfb_record_open(path, NULL, NULL, NULL, &err));
	g_assert_nonnull(err);
	g_free(err);
	g_unlink(path);
	/* ended at once */
	r = sfb_record_open(path, NULL, NULL, NULL, &err);
	g_assert_true(sfb_record_close(r));
	g_assert_true(g_file_get_contents(path, &wav, &size, NULL));
	g_assert_cmpuint(size, ==, 44);
	g_free(wav);
	g_unlink(path);
	g_rmdir(dir);
	g_free(path);
	g_free(dir);
	return 0;
}
