// GPLv2+
#include "wavein.h"
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUFFERS 8

struct wave_in {
    HWAVEIN device;
    HANDLE ready,thread;
    volatile LONG closing;
    struct wave_in_calls calls;
    void *ctx;
    size_t samples;
    WAVEHDR headers[BUFFERS];
    int16_t *pcm;
};

static DWORD WINAPI capture(void *arg)
{
    struct wave_in *w=arg;
    unsigned next=0;
    for (;;) {
        WaitForSingleObject(w->ready,INFINITE);
        while (!w->closing && (w->headers[next].dwFlags & WHDR_DONE)) {
            WAVEHDR *h=&w->headers[next];
            if (h->dwBytesRecorded==w->samples*sizeof(int16_t))
                w->calls.frame(w->ctx,(const int16_t *)h->lpData,w->samples);
            h->dwFlags&=~WHDR_DONE;
            if (waveInAddBuffer(w->device,h,sizeof *h)!=MMSYSERR_NOERROR) {
                w->calls.lost(w->ctx);
                return 0;
            }
            next=(next+1)%BUFFERS;
        }
        if (w->closing) return 0;
    }
}

static void tell(struct wave_in *w,UINT id,const char *what,MMRESULT code)
{
    WAVEINCAPSW caps;
    char name[128]="default device",line[320];
    if (id!=WAVE_MAPPER && waveInGetDevCapsW(id,&caps,sizeof caps)==MMSYSERR_NOERROR)
        WideCharToMultiByte(CP_UTF8,0,caps.szPname,-1,name,sizeof name,NULL,NULL);
    snprintf(line,sizeof line,"waveIn %s: %s (%u)",name,what,(unsigned)code);
    w->calls.log(w->ctx,line);
}

static void release(struct wave_in *w)
{
    if (w->device) {
        waveInReset(w->device);
        for (int i=0;i<BUFFERS;++i) waveInUnprepareHeader(w->device,&w->headers[i],sizeof(WAVEHDR));
        waveInClose(w->device);
        w->device=NULL;
    }
    memset(w->headers,0,sizeof w->headers);
}

static BOOL begin(struct wave_in *w,UINT id,unsigned rate)
{
    WAVEFORMATEX format={WAVE_FORMAT_PCM,1,rate,rate*2,2,16,0};
    MMRESULT r=waveInOpen(&w->device,id,&format,(DWORD_PTR)w->ready,0,CALLBACK_EVENT);
    if (r!=MMSYSERR_NOERROR) {
        w->device=NULL;
        tell(w,id,"did not open",r);
        return FALSE;
    }
    for (int i=0;i<BUFFERS && r==MMSYSERR_NOERROR;++i) {
        WAVEHDR *h=&w->headers[i];
        h->lpData=(LPSTR)(w->pcm+i*w->samples);
        h->dwBufferLength=(DWORD)(w->samples*sizeof(int16_t));
        r=waveInPrepareHeader(w->device,h,sizeof *h);
        if (r==MMSYSERR_NOERROR) r=waveInAddBuffer(w->device,h,sizeof *h);
    }
    if (r==MMSYSERR_NOERROR) r=waveInStart(w->device);
    tell(w,id,r==MMSYSERR_NOERROR?"started":"did not start",r);
    if (r==MMSYSERR_NOERROR) return TRUE;
    release(w);
    return FALSE;
}

struct wave_in *wave_in_open(unsigned rate,const struct wave_in_calls *calls,void *ctx)
{
    struct wave_in *w=calloc(1,sizeof *w);
    if (!w) return NULL;
    w->calls=*calls; w->ctx=ctx; w->samples=rate/50;
    w->pcm=calloc(BUFFERS*w->samples,sizeof(int16_t));
    w->ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (w->pcm && w->ready) {
        BOOL open=begin(w,WAVE_MAPPER,rate);
        const UINT count=waveInGetNumDevs();
        for (UINT id=0;!open && id<count;++id) open=begin(w,id,rate);
        if (open) w->thread=CreateThread(NULL,0,capture,w,0,NULL);
    }
    if (w->thread) return w;
    wave_in_close(w);
    return NULL;
}

void wave_in_close(struct wave_in *w)
{
    if (!w) return;
    InterlockedExchange(&w->closing,1);
    if (w->thread) {
        SetEvent(w->ready);
        WaitForSingleObject(w->thread,INFINITE);
        CloseHandle(w->thread);
    }
    release(w);
    if (w->ready) CloseHandle(w->ready);
    free(w->pcm);
    free(w);
}
