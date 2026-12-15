/*
 * ITU-T G.722 sub-band ADPCM, 64 kbit/s mode only (6-bit low band, 2-bit
 * high band). Follows the ITU-T reference algorithm (blocks 1L..4H, QMF).
 * GPLv2+.
 */
#include "sfb-g722.h"

#include <string.h>

static int saturate(int amp)
{
	if (amp > 32767) return 32767;
	if (amp < -32768) return -32768;
	return amp;
}

/* QMF filter coefficients (transmit and receive) */
static const int qmf_coeffs[12] = { 3, -11, 12, 32, -210, 951, 3876, -805, 362, -156, 53, -11 };

/* low band quantiser decision levels (QUANTL) */
static const int q6[32] = {
	   0,   35,   72,  110,  150,  190,  233,  276,
	 323,  370,  422,  473,  530,  587,  650,  714,
	 786,  858,  940, 1023, 1121, 1219, 1339, 1458,
	1612, 1765, 1980, 2195, 2557, 2919,    0,    0,
};
static const int iln[32] = {
	 0, 63, 62, 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19,
	18, 17, 16, 15, 14, 13, 12, 11, 10,  9,  8,  7,  6,  5,  4,  0,
};
static const int ilp[32] = {
	 0, 61, 60, 59, 58, 57, 56, 55, 54, 53, 52, 51, 50, 49, 48, 47,
	46, 45, 44, 43, 42, 41, 40, 39, 38, 37, 36, 35, 34, 33, 32,  0,
};
static const int ihn[3] = { 0, 1, 0 };
static const int ihp[3] = { 0, 3, 2 };

/* inverse quantisers and scale factor adaptation */
static const int qm2[4] = { -7408, -1616, 7408, 1616 };
static const int qm4[16] = {
	    0, -20456, -12896, -8968, -6288, -4240, -2584, -1200,
	20456,  12896,   8968,  6288,  4240,  2584,  1200,     0,
};
static const int qm6[64] = {
	  -136,   -136,   -136,   -136, -24808, -21904, -19008, -16704,
	-14984, -13512, -12280, -11192, -10232,  -9360,  -8576,  -7856,
	 -7192,  -6576,  -6000,  -5456,  -4944,  -4464,  -4008,  -3576,
	 -3168,  -2776,  -2400,  -2032,  -1688,  -1360,  -1040,   -728,
	 24808,  21904,  19008,  16704,  14984,  13512,  12280,  11192,
	 10232,   9360,   8576,   7856,   7192,   6576,   6000,   5456,
	  4944,   4464,   4008,   3576,   3168,   2776,   2400,   2032,
	  1688,   1360,   1040,    728,    432,    136,   -432,   -136,
};
static const int wl[8] = { -60, -30, 58, 172, 334, 538, 1198, 3042 };
static const int rl42[16] = { 0, 7, 6, 5, 4, 3, 2, 1, 7, 6, 5, 4, 3, 2, 1, 0 };
static const int ilb[32] = {
	2048, 2093, 2139, 2186, 2233, 2282, 2332, 2383,
	2435, 2489, 2543, 2599, 2656, 2714, 2774, 2834,
	2896, 2960, 3025, 3091, 3158, 3228, 3298, 3371,
	3444, 3520, 3597, 3676, 3756, 3838, 3922, 4008,
};
static const int wh[3] = { 0, -214, 798 };
static const int rh2[4] = { 2, 1, 2, 1 };

/* Block 4: reconstruction, pole/zero predictor adaptation and prediction */
static void block4(struct sfb_g722_band *b, int d)
{
	int wd1, wd2, wd3, i;

	/* RECONS, PARREC */
	b->d[0] = d;
	b->r[0] = saturate(b->s + d);
	b->p[0] = saturate(b->sz + d);

	/* UPPOL2 */
	for (i = 0; i < 3; i++)
		b->sg[i] = b->p[i] >> 15;
	wd1 = saturate(b->a[1] * 4);
	wd2 = (b->sg[0] == b->sg[1]) ? -wd1 : wd1;
	if (wd2 > 32767) wd2 = 32767;
	wd3 = (wd2 >> 7) + ((b->sg[0] == b->sg[2]) ? 128 : -128);
	wd3 += (b->a[2] * 32512) >> 15;
	if (wd3 > 12288) wd3 = 12288;
	else if (wd3 < -12288) wd3 = -12288;
	b->ap[2] = wd3;

	/* UPPOL1 */
	b->sg[0] = b->p[0] >> 15;
	b->sg[1] = b->p[1] >> 15;
	wd1 = (b->sg[0] == b->sg[1]) ? 192 : -192;
	wd2 = (b->a[1] * 32640) >> 15;
	b->ap[1] = saturate(wd1 + wd2);
	wd3 = saturate(15360 - b->ap[2]);
	if (b->ap[1] > wd3) b->ap[1] = wd3;
	else if (b->ap[1] < -wd3) b->ap[1] = -wd3;

	/* UPZERO */
	wd1 = (d == 0) ? 0 : 128;
	b->sg[0] = d >> 15;
	for (i = 1; i < 7; i++) {
		b->sg[i] = b->d[i] >> 15;
		wd2 = (b->sg[i] == b->sg[0]) ? wd1 : -wd1;
		wd3 = (b->b[i] * 32640) >> 15;
		b->bp[i] = saturate(wd2 + wd3);
	}

	/* DELAYA */
	for (i = 6; i > 0; i--) {
		b->d[i] = b->d[i - 1];
		b->b[i] = b->bp[i];
	}
	for (i = 2; i > 0; i--) {
		b->r[i] = b->r[i - 1];
		b->p[i] = b->p[i - 1];
		b->a[i] = b->ap[i];
	}

	/* FILTEP */
	wd1 = saturate(b->r[1] + b->r[1]);
	wd1 = (b->a[1] * wd1) >> 15;
	wd2 = saturate(b->r[2] + b->r[2]);
	wd2 = (b->a[2] * wd2) >> 15;
	b->sp = saturate(wd1 + wd2);

	/* FILTEZ */
	b->sz = 0;
	for (i = 6; i > 0; i--) {
		wd1 = saturate(b->d[i] + b->d[i]);
		b->sz += (b->b[i] * wd1) >> 15;
	}
	b->sz = saturate(b->sz);

	/* PREDIC */
	b->s = saturate(b->sp + b->sz);
}

/* LOGSCL/SCALEL (low) and LOGSCH/SCALEH (high) */
static void adapt_low(struct sfb_g722_band *b, int ril)
{
	int nb = ((b->nb * 127) >> 7) + wl[rl42[ril]];
	if (nb < 0) nb = 0;
	else if (nb > 18432) nb = 18432;
	b->nb = nb;
	int wd1 = (nb >> 6) & 31, wd2 = 8 - (nb >> 11);
	int wd3 = (wd2 < 0) ? (ilb[wd1] << -wd2) : (ilb[wd1] >> wd2);
	b->det = wd3 << 2;
}

static void adapt_high(struct sfb_g722_band *b, int ihigh)
{
	int nb = ((b->nb * 127) >> 7) + wh[rh2[ihigh]];
	if (nb < 0) nb = 0;
	else if (nb > 22528) nb = 22528;
	b->nb = nb;
	int wd1 = (nb >> 6) & 31, wd2 = 10 - (nb >> 11);
	int wd3 = (wd2 < 0) ? (ilb[wd1] << -wd2) : (ilb[wd1] >> wd2);
	b->det = wd3 << 2;
}

void sfb_g722_init(sfb_g722_state *s)
{
	memset(s, 0, sizeof *s);
	s->band[0].det = 32;
	s->band[1].det = 8;
}

size_t sfb_g722_encode(sfb_g722_state *s, uint8_t *out, const int16_t *pcm, size_t samples)
{
	size_t n = 0;
	for (size_t j = 0; j + 1 < samples; j += 2) {
		/* transmit QMF */
		memmove(&s->x[0], &s->x[2], 22 * sizeof s->x[0]);
		s->x[22] = pcm[j];
		s->x[23] = pcm[j + 1];
		int sumodd = 0, sumeven = 0;
		for (int i = 0; i < 12; i++) {
			sumodd += s->x[2 * i] * qmf_coeffs[i];
			sumeven += s->x[2 * i + 1] * qmf_coeffs[11 - i];
		}
		int xlow = (sumeven + sumodd) >> 14;
		int xhigh = (sumeven - sumodd) >> 14;

		/* low band: SUBTRA, QUANTL */
		struct sfb_g722_band *lo = &s->band[0];
		int el = saturate(xlow - lo->s);
		int wd = (el >= 0) ? el : -(el + 1);
		int i;
		for (i = 1; i < 30; i++)
			if (wd < ((q6[i] * lo->det) >> 12)) break;
		int ilow = (el < 0) ? iln[i] : ilp[i];
		int ril = ilow >> 2;   /* INVQAL uses the 4 most significant bits */
		int dlow = (lo->det * qm4[ril]) >> 15;
		adapt_low(lo, ril);
		block4(lo, dlow);

		/* high band: SUBTRH, QUANTH */
		struct sfb_g722_band *hi = &s->band[1];
		int eh = saturate(xhigh - hi->s);
		wd = (eh >= 0) ? eh : -(eh + 1);
		int mih = (wd >= ((564 * hi->det) >> 12)) ? 2 : 1;
		int ihigh = (eh < 0) ? ihn[mih] : ihp[mih];
		int dhigh = (hi->det * qm2[ihigh]) >> 15;
		adapt_high(hi, ihigh);
		block4(hi, dhigh);

		out[n++] = (uint8_t) ((ihigh << 6) | ilow);
	}
	return n;
}

size_t sfb_g722_decode(sfb_g722_state *s, int16_t *pcm, const uint8_t *in, size_t len)
{
	size_t n = 0;
	for (size_t j = 0; j < len; j++) {
		int code = in[j];
		int ilow = code & 0x3f, ihigh = (code >> 6) & 0x03;

		/* low band: INVQBL (6 bit) for output, INVQAL (4 bit) for adaptation */
		struct sfb_g722_band *lo = &s->band[0];
		int rlow = lo->s + ((lo->det * qm6[ilow]) >> 15);
		if (rlow > 16383) rlow = 16383;
		else if (rlow < -16384) rlow = -16384;
		int ril = ilow >> 2;
		int dlow = (lo->det * qm4[ril]) >> 15;
		adapt_low(lo, ril);
		block4(lo, dlow);

		/* high band: INVQAH */
		struct sfb_g722_band *hi = &s->band[1];
		int dhigh = (hi->det * qm2[ihigh]) >> 15;
		int rhigh = dhigh + hi->s;
		if (rhigh > 16383) rhigh = 16383;
		else if (rhigh < -16384) rhigh = -16384;
		adapt_high(hi, ihigh);
		block4(hi, dhigh);

		/* receive QMF */
		memmove(&s->x[0], &s->x[2], 22 * sizeof s->x[0]);
		s->x[22] = rlow + rhigh;
		s->x[23] = rlow - rhigh;
		int xout1 = 0, xout2 = 0;
		for (int i = 0; i < 12; i++) {
			xout2 += s->x[2 * i] * qmf_coeffs[i];
			xout1 += s->x[2 * i + 1] * qmf_coeffs[11 - i];
		}
		pcm[n++] = (int16_t) saturate(xout1 >> 11);
		pcm[n++] = (int16_t) saturate(xout2 >> 11);
	}
	return n;
}
