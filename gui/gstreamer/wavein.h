// The microphone through waveIn: Windows converts the format itself, so it opens
// devices that refuse WASAPI with their own format (E_INVALIDARG). GPLv2+
#pragma once
#include <stddef.h>
#include <stdint.h>
struct wave_in;
struct wave_in_calls {
    void (*frame)(void *ctx,const int16_t *pcm,size_t samples);   // 20 ms, on a private thread
    void (*log)(void *ctx,const char *text);
    void (*lost)(void *ctx);                                      // the device is gone, same thread
};
// Mono, 16 bit. The default device first, then the others. NULL when none opens.
struct wave_in *wave_in_open(unsigned rate,const struct wave_in_calls *calls,void *ctx);
void wave_in_close(struct wave_in *w);   // no calls after it returns
