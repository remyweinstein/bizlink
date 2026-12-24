#pragma once
#include "csipe.h"
#ifdef __cplusplus
extern "C" {
#endif
void gst_session(sfb_client *);
// Only the microphone, for voice input; ended by sfb_audio_stop(). Without a working one no frames come.
struct sfb_audio *gst_microphone_start(unsigned rate,void (*frame)(void *ctx,const int16_t *pcm,size_t samples),void *ctx);
bool gst_video_control(void *call, int action);
typedef void (*gst_frame_callback)(void *,const uint8_t *,int,int,int);
// The newest picture, if there is one since the last time; again: also the last one of a screen
// over RDP, which may stay the same for long.
void gst_take_video_frame(void *call,gst_frame_callback callback,void *context,bool again);
// The newest picture of our own camera, not mirrored; nothing while it is off.
void gst_take_preview_frame(void *call,gst_frame_callback callback,void *context);
// A screen is being sent; which one (ShareOverlay::Area), x and y are for GST_SCREEN_MONITOR.
enum { GST_SCREEN_PRIMARY, GST_SCREEN_DESKTOP, GST_SCREEN_MONITOR, GST_SCREEN_WINDOW };
typedef void (*gst_screen_callback)(void *context,void *call,int area,int x,int y);
// Before a share: the user wants to let the other person control the screen.
void gst_offer_control(bool offered);
// The user lets the person control the screen of this call, or no more. false: it cannot be done here.
bool gst_let_control(void *call,bool let);
void gst_on_screen(gst_screen_callback callback,void *context);
#ifdef __cplusplus
}
#endif
