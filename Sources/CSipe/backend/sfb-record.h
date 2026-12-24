/* Recording of a call: a 16 kHz stereo WAV, we on the left, the others on
 * the right. GPLv2+. */
#ifndef SFB_RECORD_H
#define SFB_RECORD_H

#include <glib.h>
#include <stddef.h>
#include <stdint.h>

#define SFB_RECORD_RATE 16000

enum { SFB_RECORD_US, SFB_RECORD_THEM };

struct sfb_record;

/* Creates the file, which must not exist; only its owner can read it.
 * clock: microseconds, NULL = g_get_monotonic_time. failed: told once, on a
 * thread of the recording, that nothing more can be written; sfb_record_close()
 * is still needed, from another thread. NULL on failure, *err = why (g_free). */
struct sfb_record *sfb_record_open(const char *path, gint64 (*clock)(void),
				   void (*failed)(void *ctx), void *ctx, gchar **err);

/* A piece of sound that has just been heard, at 8000 or 16000 Hz (any thread).
 * Never waits for the disk. Where nothing comes there is silence. */
void sfb_record_feed(struct sfb_record *r, int side, const int16_t *pcm, size_t samples, unsigned rate);

/* Writes the rest; nothing may be fed any more. FALSE: the file is not whole. */
gboolean sfb_record_close(struct sfb_record *r);

#endif
