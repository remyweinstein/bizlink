// Device-free loopback through the production capture and playback paths.
#define SFB_TEST_DEVICES
#include "devices.c"
#include "hands.c"

static gint audioFrames,playedFrames,videoFrames;
static sfb_video_cb receiveVideo;
static void *sinkCtx;

void sfb_video_set_sink(sfb_client *client,sfb_video_cb cb,void *ctx)
{
    receiveVideo=cb;
    sinkCtx=ctx;
}

void sfb_video_send(sfb_client *client,void *call,const uint8_t *avcc,size_t len,uint32_t timestamp)
{
    receiveVideo(sinkCtx,call,SFB_VIDEO_FRAME,avcc,len,0,0);
}

static void decoded(void *ctx,const uint8_t *pixels,int width,int height,int stride)
{
    g_assert_nonnull(pixels);
    g_assert_cmpint(width,>,0);
    g_assert_cmpint(height,>,0);
    g_assert_cmpint(stride,>=,width*4);
    ++videoFrames;
}

static int ownFrames;
static void own(void *ctx,const uint8_t *pixels,int width,int height,int stride)
{
    g_assert_nonnull(pixels);
    g_assert_cmpint(width,==,640);
    g_assert_cmpint(height,==,360);
    ++ownFrames;
}

void sfb_video_request_keyframe(sfb_client *client,void *call) {}
void sfb_call_hangup(sfb_client *client,void *call) {}
void sfb_screen_set_input(sfb_client *client,sfb_input_cb cb,void *ctx) {}
static gint overRdp,wholePictures;
bool sfb_screen_over_rdp(void *call) { return g_atomic_int_get(&overRdp); }
void sfb_screen_frame(sfb_client *client,void *call,const uint8_t *bgrx,size_t stride,unsigned w,unsigned h)
{
    g_assert_cmpuint(stride,>=,w*4);
    g_assert_cmpuint(w,==,800);   // as large as the screen itself
    g_assert_cmpuint(h,==,500);
    g_atomic_int_inc(&wholePictures);
}

// Our screen, as video first, then whole over RDP, then as video again.
static gint encoded;
static void count_video(void *ctx,void *call,sfb_video_kind kind,const uint8_t *data,size_t len,unsigned w,unsigned h)
{
    g_atomic_int_inc(&encoded);
}
static void wait_more(gint *count)
{
    const int now=g_atomic_int_get(count);
    for (int i=0;i<100 && g_atomic_int_get(count)<now+3;++i) g_usleep(50000);
    g_assert_cmpint(g_atomic_int_get(count),>=,now+3);
}
static void check_ways(void)
{
    const sfb_video_cb usual=receiveVideo;
    receiveVideo=count_video;
    struct video *v=g_new0(struct video,1);
#ifdef HAVE_PORTAL
    v->remote=-1;
#endif
    g_assert_true(send_video(v,"videotestsrc is-live=true ! video/x-raw,width=800,height=500",true));
    wait_more(&encoded);
    g_assert_cmpint(g_atomic_int_get(&wholePictures),==,0);
    g_atomic_int_set(&overRdp,1);
    wait_more(&wholePictures);
    g_assert_cmpint(g_atomic_int_get(&v->sent_width),==,800);
    g_usleep(200000);
    const int before=g_atomic_int_get(&encoded);
    wait_more(&wholePictures);
    g_assert_cmpint(g_atomic_int_get(&encoded),==,before);   // the encoder rests
    g_atomic_int_set(&overRdp,0);
    wait_more(&encoded);
    destroy(v);
    receiveVideo=usual;
}
static void check_keys(void)
{
    for (int scan=1;scan<0x200;++scan) if (hands_evdev(scan)) g_assert_cmpint(hands_scan(hands_evdev(scan)),==,scan);
    g_assert_cmpint(hands_evdev(0x14b),==,105);
    g_assert_cmpint(hands_evdev(0),==,0);
}

// A screen over RDP: whole pictures, with the video pipeline idle.
static int screens,screenWidth;
static void screen(void *ctx,const uint8_t *pixels,int width,int height,int stride)
{
    g_assert_cmpint(stride,==,width*4);
    g_assert_cmpint(pixels[(height-1)*stride],==,0x5a);
    screenWidth=width;
    ++screens;
}
static void check_screen(void)
{
    int call=0;
    guint8 *pixels=g_malloc(100*60*4);
    memset(pixels,0x5a,100*60*4);
    receiveVideo(sinkCtx,&call,SFB_VIDEO_PIXELS,pixels,100*60*4,100,60);   // nobody looks yet
    gst_take_video_frame(&call,screen,NULL,true);
    g_assert_cmpint(screens,==,0);
    g_assert_true(gst_video_control(&call,1));
    receiveVideo(sinkCtx,&call,SFB_VIDEO_PIXELS,pixels,100*60*4,100,60);
    gst_take_video_frame(&call,screen,NULL,false);
    gst_take_video_frame(&call,screen,NULL,false);   // nothing new
    g_assert_cmpint(screens,==,1);
    gst_take_video_frame(&call,screen,NULL,true);    // a window opened later
    g_assert_cmpint(screens,==,2);
    receiveVideo(sinkCtx,&call,SFB_VIDEO_PIXELS,pixels,50*40*4,50,40);
    gst_take_video_frame(&call,screen,NULL,false);
    g_assert_cmpint(screenWidth,==,50);
    gst_video_control(&call,0);
    gst_take_video_frame(&call,screen,NULL,true);
    g_assert_cmpint(screens,==,3);
    g_free(pixels);
}

static void captured(void *ctx,const int16_t *pcm,size_t n)
{
    g_assert_cmpuint(n,==,320);
    g_atomic_int_inc(&audioFrames);
}

static void played(GstElement *sink,GstBuffer *buf,GstPad *pad,gpointer ctx)
{
    if (gst_buffer_get_size(buf)>0) g_atomic_int_inc(&playedFrames);
}

int main(void)
{
    int id=0;
    gst_session((sfb_client*)&id);
    // The speakers of the Linux build cannot be opened here, but their line must be valid.
    GstElement *speakers=pipeline("audiotestsrc ! " AUTO_AUDIO_OUT);
    g_assert_nonnull(speakers);
    gst_object_unref(speakers);
    check_screen();
    check_ways();
    check_keys();
    const char *err=NULL;
    struct sfb_audio *audio=sfb_audio_start(16000,captured,NULL,&err);
    g_assert_nonnull(audio);
    GstElement *output=gst_bin_get_by_name(GST_BIN(audio->playback),"audioOutput");
    g_signal_connect(output,"handoff",G_CALLBACK(played),NULL);
    gst_object_unref(output);
    int16_t silence[320]={0};
    sfb_audio_play(audio,silence,320);
    g_assert_true(gst_video_control(&id,1));
    g_assert_true(gst_video_control(&id,2));
    for (int i=0;i<200 && (g_atomic_int_get(&audioFrames)<3 ||
                          g_atomic_int_get(&playedFrames)<1 || videoFrames<3 || ownFrames<3);++i) {
        while (g_main_context_iteration(NULL,FALSE)) {}   // the next microphone opens from here
        gst_take_video_frame(&id,decoded,NULL,false);
        gst_take_preview_frame(&id,own,NULL);
        g_usleep(50000);
    }
    // Our camera off: no more of its picture; theirs off: the last one is dropped.
    g_assert_cmpint(ownFrames,>=,3);
    g_assert_true(gst_video_control(&id,4));
    ownFrames=0;
    gst_take_preview_frame(&id,own,NULL);
    g_assert_cmpint(ownFrames,==,0);
    g_usleep(300000);
    g_assert_true(gst_video_control(&id,5));
    const int shown=videoFrames;
    gst_take_video_frame(&id,decoded,NULL,false);
    g_assert_cmpint(videoFrames,==,shown);
    gst_video_control(&id,0);
    gst_session(NULL);
    g_assert_cmpuint(audio->microphone,==,3);   // the two broken ones were passed over
    g_assert_cmpint(g_atomic_int_get(&microphoneProblems),==,0);
    // Nothing left to try: the problem is told once and the speakers go on.
    close_microphone(audio);
    open_microphone(audio);
    g_assert_cmpint(g_atomic_int_get(&microphoneProblems),==,1);
    g_assert_nonnull(audio->playback);
    sfb_audio_stop(audio);
    g_assert_cmpint(g_atomic_int_get(&audioFrames),>=,3);
    g_assert_cmpint(g_atomic_int_get(&playedFrames),>=,1);
    g_assert_cmpint(videoFrames,>=,3);
    return 0;
}
