/*
 * Audio device I/O for calls: one VoiceProcessingIO unit (built-in echo
 * cancellation / AGC), 8 or 16 kHz mono int16 on the client side, 20 ms frames.
 * GPLv2+.
 */
#include "sfb-audio.h"

#ifndef SFB_QT_MEDIA
#include <AudioToolbox/AudioToolbox.h>
#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- ring buffer (int16, mutex protected) ---------------- */

#define RING_CAP (SFB_AUDIO_MAX_RATE)   /* 1 s */

struct ring {
	int16_t data[RING_CAP];
	size_t head, len;   /* read position, fill */
	os_unfair_lock lock;
};

static void ring_push(struct ring *r, const int16_t *in, size_t n, size_t max_fill)
{
	os_unfair_lock_lock(&r->lock);
	for (size_t i = 0; i < n; i++) {
		if (r->len == RING_CAP) { r->head = (r->head + 1) % RING_CAP; r->len--; }
		r->data[(r->head + r->len) % RING_CAP] = in[i];
		r->len++;
	}
	/* bound latency: drop the oldest audio beyond max_fill */
	if (max_fill && r->len > max_fill) {
		size_t drop = r->len - max_fill;
		r->head = (r->head + drop) % RING_CAP;
		r->len -= drop;
	}
	os_unfair_lock_unlock(&r->lock);
}

static size_t ring_pop(struct ring *r, int16_t *out, size_t n)
{
	os_unfair_lock_lock(&r->lock);
	size_t got = n < r->len ? n : r->len;
	for (size_t i = 0; i < got; i++)
		out[i] = r->data[(r->head + i) % RING_CAP];
	r->head = (r->head + got) % RING_CAP;
	r->len -= got;
	os_unfair_lock_unlock(&r->lock);
	return got;
}

/* ---------------- device ---------------- */

struct sfb_audio {
	AudioUnit unit;
	sfb_audio_capture_cb cb;
	void *ctx;
	dispatch_queue_t send_q;
	struct ring capture, playback;
	atomic_bool muted;
	atomic_bool running;
	int16_t render_buf[4096];
	unsigned rate, frame;
	bool primed;
	unsigned underruns;   /* playback waits for 60 ms of audio before starting */
};

static OSStatus input_cb(void *ref, AudioUnitRenderActionFlags *flags,
			 const AudioTimeStamp *ts, UInt32 bus, UInt32 frames,
			 AudioBufferList *unused)
{
	(void) unused;
	struct sfb_audio *a = ref;
	if (!atomic_load(&a->running) || frames > 4096) return noErr;

	AudioBufferList abl = { 1, { { 1, frames * sizeof(int16_t), a->render_buf } } };
	OSStatus st = AudioUnitRender(a->unit, flags, ts, bus, frames, &abl);
	if (st != noErr) return st;

	if (atomic_load(&a->muted))
		memset(a->render_buf, 0, frames * sizeof(int16_t));
	ring_push(&a->capture, a->render_buf, frames, 0);

	/* hand complete 20 ms frames to the network queue */
	for (;;) {
		os_unfair_lock_lock(&a->capture.lock);
		bool have = a->capture.len >= a->frame;
		os_unfair_lock_unlock(&a->capture.lock);
		if (!have) break;
		size_t fn = a->frame;
		int16_t *frame = malloc(fn * sizeof(int16_t));
		ring_pop(&a->capture, frame, fn);
		dispatch_async(a->send_q, ^{
			if (atomic_load(&a->running)) a->cb(a->ctx, frame, fn);
			free(frame);
		});
	}
	return noErr;
}

static OSStatus render_cb(void *ref, AudioUnitRenderActionFlags *flags,
			  const AudioTimeStamp *ts, UInt32 bus, UInt32 frames,
			  AudioBufferList *io)
{
	(void) flags; (void) ts; (void) bus;
	struct sfb_audio *a = ref;
	int16_t *out = io->mBuffers[0].mData;
	size_t got = 0;

	if (!a->primed) {
		os_unfair_lock_lock(&a->playback.lock);
		a->primed = a->playback.len >= 5 * a->frame;   /* 100 ms: jitter over the Edge */
		os_unfair_lock_unlock(&a->playback.lock);
	}
	if (a->primed) got = ring_pop(&a->playback, out, frames);
	if (got < frames) {
		memset(out + got, 0, (frames - got) * sizeof(int16_t));
		if (a->primed && got == 0) { a->primed = false; a->underruns++; }   /* underrun: re-buffer */
	}
	return noErr;
}

struct sfb_audio *sfb_audio_start(unsigned rate, sfb_audio_capture_cb cb, void *ctx, const char **err)
{
	AudioComponentDescription desc = {
		.componentType = kAudioUnitType_Output,
		.componentSubType = kAudioUnitSubType_VoiceProcessingIO,
		.componentManufacturer = kAudioUnitManufacturer_Apple,
	};
	AudioComponent comp = AudioComponentFindNext(NULL, &desc);
	if (!comp) { *err = "VoiceProcessingIO unavailable"; return NULL; }

	struct sfb_audio *a = calloc(1, sizeof *a);
	a->cb = cb;
	a->ctx = ctx;
	a->rate = rate == 16000 ? 16000 : 8000;
	a->frame = a->rate / 50;
	a->capture.lock = OS_UNFAIR_LOCK_INIT;
	a->playback.lock = OS_UNFAIR_LOCK_INIT;
	a->send_q = dispatch_queue_create("ru.sfbmac.audio-send", DISPATCH_QUEUE_SERIAL);

	OSStatus st = AudioComponentInstanceNew(comp, &a->unit);
	if (st) { *err = "cannot create audio unit"; goto fail; }

	UInt32 one = 1;
	st = AudioUnitSetProperty(a->unit, kAudioOutputUnitProperty_EnableIO,
				  kAudioUnitScope_Input, 1, &one, sizeof one);
	if (st) { *err = "cannot enable microphone input"; goto fail; }

	AudioStreamBasicDescription fmt = {
		.mSampleRate = a->rate,
		.mFormatID = kAudioFormatLinearPCM,
		.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
		.mBytesPerPacket = 2, .mFramesPerPacket = 1, .mBytesPerFrame = 2,
		.mChannelsPerFrame = 1, .mBitsPerChannel = 16,
	};
	/* our side of the unit: output of input bus (1), input of output bus (0) */
	st = AudioUnitSetProperty(a->unit, kAudioUnitProperty_StreamFormat,
				  kAudioUnitScope_Output, 1, &fmt, sizeof fmt);
	if (!st) st = AudioUnitSetProperty(a->unit, kAudioUnitProperty_StreamFormat,
					   kAudioUnitScope_Input, 0, &fmt, sizeof fmt);
	if (st) { *err = "audio format not accepted"; goto fail; }

	AURenderCallbackStruct in = { input_cb, a }, out = { render_cb, a };
	st = AudioUnitSetProperty(a->unit, kAudioOutputUnitProperty_SetInputCallback,
				  kAudioUnitScope_Global, 1, &in, sizeof in);
	if (!st) st = AudioUnitSetProperty(a->unit, kAudioUnitProperty_SetRenderCallback,
					   kAudioUnitScope_Input, 0, &out, sizeof out);
	if (st) { *err = "cannot install audio callbacks"; goto fail; }

	/* the system AGC pumps the level up and down between words; the peer's
	 * client levels the call itself */
	UInt32 zero = 0;
	AudioUnitSetProperty(a->unit, kAUVoiceIOProperty_VoiceProcessingEnableAGC,
			     kAudioUnitScope_Global, 0, &zero, sizeof zero);

	if (AudioUnitInitialize(a->unit)) { *err = "cannot initialise audio unit (microphone access?)"; goto fail; }
	atomic_store(&a->running, true);
	if (AudioOutputUnitStart(a->unit)) {
		atomic_store(&a->running, false);
		AudioUnitUninitialize(a->unit);
		*err = "cannot start audio unit";
		goto fail;
	}
	return a;

fail:
	if (a->unit) AudioComponentInstanceDispose(a->unit);
	dispatch_release(a->send_q);
	free(a);
	return NULL;
}

void sfb_audio_stop(struct sfb_audio *a)
{
	if (!a) return;
	atomic_store(&a->running, false);
	AudioOutputUnitStop(a->unit);   /* synchronous: no more render callbacks */
	AudioUnitUninitialize(a->unit);
	AudioComponentInstanceDispose(a->unit);
	dispatch_sync(a->send_q, ^{});   /* drain pending frames */
	dispatch_release(a->send_q);
	free(a);
}

void sfb_audio_play(struct sfb_audio *a, const int16_t *pcm, size_t samples)
{
	/* keep at most 200 ms queued: bounded latency over perfect continuity */
	if (a) ring_push(&a->playback, pcm, samples, a->rate * 3 / 10);
}

void sfb_audio_set_muted(struct sfb_audio *a, bool muted)
{
	if (a) atomic_store(&a->muted, muted);
}

#endif
/* ---------------- G.711 (ITU-T reference algorithm) ---------------- */

uint8_t sfb_g711_ulaw_encode(int16_t s)
{
	const int BIAS = 0x84, CLIP = 32635;
	int sign = (s >> 8) & 0x80;
	int v = sign ? -(int) s : s;
	if (v > CLIP) v = CLIP;
	v += BIAS;
	int exp = 7;
	for (int mask = 0x4000; (v & mask) == 0 && exp > 0; mask >>= 1) exp--;
	int mant = (v >> (exp + 3)) & 0x0F;
	return (uint8_t) ~(sign | (exp << 4) | mant);
}

int16_t sfb_g711_ulaw_decode(uint8_t u)
{
	u = ~u;
	int sign = u & 0x80, exp = (u >> 4) & 0x07, mant = u & 0x0F;
	int v = ((mant << 3) + 0x84) << exp;
	v -= 0x84;
	return (int16_t) (sign ? -v : v);
}

uint8_t sfb_g711_alaw_encode(int16_t s)
{
	int sign = (s & 0x8000) ? 0 : 0x80;
	int v = s < 0 ? -(int) s - 1 : s;
	if (v > 32767) v = 32767;
	int exp = 7;
	for (int mask = 0x4000; (v & mask) == 0 && exp > 0; mask >>= 1) exp--;
	int mant = exp ? (v >> (exp + 3)) & 0x0F : (v >> 4) & 0x0F;
	return (uint8_t) ((sign | (exp << 4) | mant) ^ 0x55);
}

int16_t sfb_g711_alaw_decode(uint8_t a)
{
	a ^= 0x55;
	int sign = a & 0x80, exp = (a >> 4) & 0x07, mant = a & 0x0F;
	int v = exp ? ((mant << 4) + 0x108) << (exp - 1) : (mant << 4) + 8;
	return (int16_t) (sign ? v : -v);
}

#ifndef SFB_QT_MEDIA
unsigned sfb_audio_underruns(const struct sfb_audio *a)
{
	return a ? a->underruns : 0;
}
#endif
