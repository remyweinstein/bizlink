/* ITU-T G.722 at 64 kbit/s: 16 kHz linear PCM <-> one byte per two samples.
 * GPLv2+. */
#ifndef SFB_G722_H
#define SFB_G722_H

#include <stddef.h>
#include <stdint.h>

struct sfb_g722_band {
	int s, sp, sz;
	int r[3], a[3], ap[3], p[3];
	int d[7], b[7], bp[7], sg[7];
	int nb, det;
};

typedef struct {
	int x[24];                       /* QMF delay line */
	struct sfb_g722_band band[2];    /* 0 = low, 1 = high */
} sfb_g722_state;

void sfb_g722_init(sfb_g722_state *s);
/* `samples` must be even; writes samples / 2 bytes. Returns bytes written. */
size_t sfb_g722_encode(sfb_g722_state *s, uint8_t *out, const int16_t *pcm, size_t samples);
/* Writes 2 * len samples. Returns samples written. */
size_t sfb_g722_decode(sfb_g722_state *s, int16_t *pcm, const uint8_t *in, size_t len);

#endif
