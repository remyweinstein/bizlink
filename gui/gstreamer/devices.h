#pragma once
#include "csipe.h"
#ifdef __cplusplus
extern "C" {
#endif
void gst_session(sfb_client *);
bool gst_video_control(void *call, int action);
typedef void (*gst_frame_callback)(void *,const uint8_t *,int,int,int);
void gst_take_video_frame(void *call,gst_frame_callback callback,void *context);
#ifdef __cplusplus
}
#endif
