/* Recording of a call, see sfb-record.h. GPLv2+.
 *
 * Both sides are laid on one time line by the clock, not by the count of what
 * came: on hold, in a silence or in a gap of the network nothing comes. */
#include "sfb-record.h"

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif

#define HEADER 44
#define SLACK  (SFB_RECORD_RATE / 5)   /* later than this is a gap, not jitter */
#define AHEAD  (SFB_RECORD_RATE / 2)   /* a burst after a stall: the rest is dropped, as in playback */
#define LATE   SFB_RECORD_RATE         /* how long one side waits for the other */
#define LIMIT  ((guint64) 4000000000u) /* the sizes in a WAV have 32 bits */

struct side {
	GArray *pcm;        /* not written yet */
	guint64 end;        /* its place on the time line, samples */
	int16_t last;       /* for 8 -> 16 kHz */
};

struct sfb_record {
	GMutex lock;
	GCond wake;
	GThread *writer;
	gboolean closing;
	struct side side[2];
	guint64 written;    /* samples of each side taken by the writer */
	gint64 (*clock)(void);
	gint64 start;
	/* the writer only */
	FILE *file;
	guint64 bytes;
	gboolean broken;
	void (*failed)(void *ctx);
	void *ctx;
};

static void put16(guint8 *p, guint v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; }
static void put32(guint8 *p, guint32 v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

/* Written again and again: the file of a crashed program can be played too. */
static gboolean write_header(struct sfb_record *r)
{
	guint8 h[HEADER];
	memcpy(h, "RIFF", 4);      put32(h + 4, (guint32) (HEADER - 8 + r->bytes));
	memcpy(h + 8, "WAVEfmt ", 8);
	put32(h + 16, 16);         put16(h + 20, 1);   /* PCM */
	put16(h + 22, 2);          put32(h + 24, SFB_RECORD_RATE);
	put32(h + 28, SFB_RECORD_RATE * 4);
	put16(h + 32, 4);          put16(h + 34, 16);
	memcpy(h + 36, "data", 4); put32(h + 40, (guint32) r->bytes);
	return fseek(r->file, 0, SEEK_SET) == 0 && fwrite(h, 1, HEADER, r->file) == HEADER &&
	       fseek(r->file, 0, SEEK_END) == 0 && fflush(r->file) == 0;
}

static guint64 place(struct sfb_record *r)
{
	gint64 us = r->clock() - r->start;
	return us > 0 ? (guint64) us * SFB_RECORD_RATE / 1000000 : 0;
}

/* lock held */
static void silence_until(struct side *s, guint64 end)
{
	if (s->end >= end) return;
	g_array_set_size(s->pcm, s->pcm->len + (guint) (end - s->end));   /* cleared */
	s->end = end;
}

static gboolean write_out(struct sfb_record *r, GArray *us, GArray *them, guint n)
{
	guint8 out[4096];
	const int16_t *a = (const int16_t *) us->data, *b = (const int16_t *) them->data;
	while (n) {
		guint part = MIN(n, sizeof out / 4);
		if (r->bytes + part * 4 > LIMIT) return FALSE;
		for (guint i = 0; i < part; i++) {
			put16(out + 4 * i, (guint16) a[i]);
			put16(out + 4 * i + 2, (guint16) b[i]);
		}
		if (fwrite(out, 4, part, r->file) != part) return FALSE;
		r->bytes += part * 4;
		a += part; b += part; n -= part;
	}
	return TRUE;
}

static gpointer writer_main(gpointer data)
{
	struct sfb_record *r = data;
	GArray *out[2];
	for (int i = 0; i < 2; i++) out[i] = g_array_new(FALSE, TRUE, sizeof(int16_t));

	gboolean last = FALSE;
	while (!last) {
		g_mutex_lock(&r->lock);
		gint64 until = g_get_monotonic_time() + G_TIME_SPAN_SECOND / 4;
		while (!r->closing && g_cond_wait_until(&r->wake, &r->lock, until)) ;
		last = r->closing;
		guint64 now = place(r);
		for (int i = 0; i < 2; i++) {
			if (last) silence_until(&r->side[i], r->side[!i].end);
			else if (now > LATE) silence_until(&r->side[i], now - LATE);
		}
		guint n = (guint) (MIN(r->side[0].end, r->side[1].end) - r->written);
		for (int i = 0; i < 2; i++) {
			g_array_set_size(out[i], 0);
			g_array_append_vals(out[i], r->side[i].pcm->data, n);
			g_array_remove_range(r->side[i].pcm, 0, n);
		}
		r->written += n;
		g_mutex_unlock(&r->lock);

		if (r->broken) continue;
		if (n && !(write_out(r, out[0], out[1], n) && write_header(r))) {
			r->broken = TRUE;
			clearerr(r->file);
			write_header(r);   /* what is there can still be played */
			if (!last && r->failed) r->failed(r->ctx);
		}
	}
	for (int i = 0; i < 2; i++) g_array_unref(out[i]);
	return NULL;
}

struct sfb_record *sfb_record_open(const char *path, gint64 (*clock)(void),
				   void (*failed)(void *ctx), void *ctx, gchar **err)
{
	int fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0600);
	FILE *file = fd < 0 ? NULL : fdopen(fd, "wb");
	if (!file) {
		*err = g_strdup(g_strerror(errno));
		if (fd >= 0) { close(fd); g_unlink(path); }
		return NULL;
	}
	struct sfb_record *r = g_new0(struct sfb_record, 1);
	r->file = file;
	if (!write_header(r)) {
		*err = g_strdup(g_strerror(errno));
		fclose(file);
		g_unlink(path);
		g_free(r);
		return NULL;
	}
	g_mutex_init(&r->lock);
	g_cond_init(&r->wake);
	for (int i = 0; i < 2; i++) r->side[i].pcm = g_array_new(FALSE, TRUE, sizeof(int16_t));
	r->clock = clock ? clock : g_get_monotonic_time;
	r->start = r->clock();
	r->failed = failed;
	r->ctx = ctx;
	r->writer = g_thread_new("call-record", writer_main, r);
	return r;
}

void sfb_record_feed(struct sfb_record *r, int side, const int16_t *pcm, size_t samples, unsigned rate)
{
	if (!r || !samples) return;
	struct side *s = &r->side[side];
	guint n = (guint) samples * (rate == 8000 ? 2 : 1);

	g_mutex_lock(&r->lock);
	guint64 now = place(r);
	guint64 from = now > n ? now - n : 0;   /* it was heard until now */
	if (s->end + SLACK < from) silence_until(s, from);
	if (s->end <= now + AHEAD) {
		if (rate == 8000) {
			for (size_t i = 0; i < samples; i++) {
				int16_t two[2] = { (int16_t) (((int) s->last + pcm[i]) / 2), pcm[i] };
				g_array_append_vals(s->pcm, two, 2);
				s->last = pcm[i];
			}
		} else {
			g_array_append_vals(s->pcm, pcm, n);
		}
		s->end += n;
	}
	g_mutex_unlock(&r->lock);
}

gboolean sfb_record_close(struct sfb_record *r)
{
	if (!r) return TRUE;
	g_mutex_lock(&r->lock);
	r->closing = TRUE;
	g_cond_signal(&r->wake);
	g_mutex_unlock(&r->lock);
	g_thread_join(r->writer);

	gboolean whole = fclose(r->file) == 0 && !r->broken;
	for (int i = 0; i < 2; i++) g_array_unref(r->side[i].pcm);
	g_mutex_clear(&r->lock);
	g_cond_clear(&r->wake);
	g_free(r);
	return whole;
}
