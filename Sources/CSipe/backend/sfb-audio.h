/* Audio device I/O + G.711 for the macOS media backend. GPLv2+. */
#ifndef SFB_AUDIO_H
#define SFB_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SFB_AUDIO_MAX_RATE 16000
#define SFB_AUDIO_MAX_FRAME 320   /* 20 ms @ 16 kHz */

/* Called on a private serial queue with one 20 ms frame of captured PCM. */
typedef void (*sfb_audio_capture_cb)(void *ctx, const int16_t *pcm, size_t samples);

struct sfb_audio;

/* Opens the default input/output via VoiceProcessingIO (echo cancellation)
 * at `rate` Hz (8000 or 16000); frames are 20 ms (rate / 50 samples).
 * Returns NULL and sets *err (static string) on failure. */
struct sfb_audio *sfb_audio_start(unsigned rate, sfb_audio_capture_cb cb, void *ctx, const char **err);
unsigned sfb_audio_underruns(const struct sfb_audio *a);
void sfb_audio_stop(struct sfb_audio *a);   /* blocks until callbacks are done */

/* Queue decoded PCM for playback (any thread). */
void sfb_audio_play(struct sfb_audio *a, const int16_t *pcm, size_t samples);
void sfb_audio_set_muted(struct sfb_audio *a, bool muted);

/* G.711 */
uint8_t sfb_g711_ulaw_encode(int16_t s);
int16_t sfb_g711_ulaw_decode(uint8_t u);
uint8_t sfb_g711_alaw_encode(int16_t s);
int16_t sfb_g711_alaw_decode(uint8_t a);

#endif
