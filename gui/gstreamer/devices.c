// GStreamer devices for the SIPE media streams. GPLv2+
#ifndef SFB_TEST_DEVICES
#include "sfb-private.h"
#endif
#include "devices.h"
#include "sfb-audio.h"
#include "hands.h"
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
#include "wavein.h"
#endif
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>
#include <string.h>
#ifdef HAVE_PORTAL
#include <libportal/portal.h>
#include <unistd.h>
#endif

// "async" belongs to real sinks: autoaudiosink has none, and one unknown
// property refuses the whole pipeline. loopback.c parses this very line.
#define AUTO_AUDIO_OUT "autoaudiosink name=audioOutput sync=false"

#ifdef SFB_TEST_DEVICES
// The first two fail like a busy or forbidden microphone: at once and later.
#define AUDIO_IN "filesrc location=/nonexistent/microphone","audiotestsrc is-live=true ! identity error-after=1","audiotestsrc is-live=true"
#define AUDIO_OUT "fakesink signal-handoffs=true name=audioOutput sync=false async=false"
#define VIDEO_IN "videotestsrc is-live=true"
#else
#ifdef _WIN32
// One interface may refuse the microphone that another opens.
#define AUDIO_IN "wasapi2src","wasapisrc"   // then wavein.c
#define AUDIO_OUT "wasapisink name=audioOutput sync=false async=false"
#else
#define AUDIO_IN "autoaudiosrc"
#define AUDIO_OUT AUTO_AUDIO_OUT
#endif
#define VIDEO_IN "autovideosrc"
#endif
#define VIDEO_OUT "video/x-raw,format=BGRA ! appsink name=decoded drop=true max-buffers=1 async=false"

static const char *const microphones[]={AUDIO_IN};

static void report_audio_error(const char *message)
{
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    SIPE_LOG_ERROR("GStreamer: %s", message);
#else
    g_warning("GStreamer: %s", message);
#endif
}

static GstElement *pipeline(const char *desc)
{
    GError *error=NULL;
    GstElement *p=gst_parse_launch(desc,&error);
    if (error) {
        report_audio_error(error->message);
        g_error_free(error);
        if (p) gst_object_unref(p);
        return NULL;
    }
    return p;
}

static void stop(GstElement *p)
{
    if (!p) return;
    gst_element_set_state(p,GST_STATE_NULL);
    gst_object_unref(p);
}

static gboolean start(GstElement *p,GCallback cb,gpointer ctx)
{
    if (!p) return FALSE;
    if (cb) {
        GstElement *sink=gst_bin_get_by_name(GST_BIN(p),"capture");
        g_signal_connect(sink,"new-sample",cb,ctx);
        gst_object_unref(sink);
    }
    return gst_element_set_state(p,GST_STATE_PLAYING)!=GST_STATE_CHANGE_FAILURE;
}

struct sfb_audio {
    GstElement *capture,*playback,*play;
    guint capture_watch,playback_watch;
    unsigned rate,microphone;   // microphone: the next one of microphones[] to try
    sfb_audio_capture_cb send;
    void *ctx;
    gint muted;
    gboolean alone;             // no call: whoever records sees that no sound comes
    gsize length,filled;
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    gboolean logged_capture;
    struct wave_in *wave;
    unsigned wave_frames;
    int wave_peak;
#endif
    int16_t pcm[SFB_AUDIO_MAX_FRAME];
};

static GstFlowReturn audio_sample(GstAppSink *sink,struct sfb_audio *a)
{
    GstSample *sample=gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_EOS;
    GstBuffer *buf=gst_sample_get_buffer(sample);
    GstMapInfo m;
    if (gst_buffer_map(buf,&m,GST_MAP_READ)) {
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
        if (!a->logged_capture && m.size > 0) {
            a->logged_capture=TRUE;
            gst_element_post_message(a->capture,
                gst_message_new_application(GST_OBJECT(a->capture),
                    gst_structure_new_empty("bizlink-microphone-sample")));
        }
#endif
        for (gsize i=0;i<m.size;) {
            gsize n=MIN(a->length-a->filled,m.size-i);
            memcpy((guint8*)a->pcm+a->filled,m.data+i,n);
            a->filled+=n; i+=n;
            if (a->filled==a->length) {
                if (g_atomic_int_get(&a->muted)) memset(a->pcm,0,a->length);
                a->send(a->ctx,a->pcm,a->length/2);
                a->filled=0;
            }
        }
        gst_buffer_unmap(buf,&m);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
// Why Windows refused the device: its error code is only in GStreamer's own log.
static gint device_lines,denied;
static void device_log(GstDebugCategory *category,GstDebugLevel level,const gchar *file,const gchar *function,
                       gint line,GObject *object,GstDebugMessage *message,gpointer data)
{
    (void) file; (void) line; (void) object; (void) data;
    const char *name=gst_debug_category_get_name(category);
    if (level>GST_LEVEL_WARNING || (!strstr(name,"wasapi") && !strstr(name,"directsound"))) return;
    const char *text=gst_debug_message_get(message);
    if (strstr(text,"80070005")) g_atomic_int_set(&denied,TRUE);   // E_ACCESSDENIED
    if (g_atomic_int_add(&device_lines,1)<40)
        SIPE_LOG_WARNING("GStreamer: %s %s: %s",name,function,text);
}
static void log_devices(void)
{
    static gboolean added;
    g_atomic_int_set(&device_lines,0);
    g_atomic_int_set(&denied,FALSE);
    if (added) return;
    added=TRUE;
    gst_debug_set_active(TRUE);
    gst_debug_set_threshold_for_name("*wasapi*",GST_LEVEL_WARNING);
    gst_debug_set_threshold_for_name("*directsound*",GST_LEVEL_WARNING);
    gst_debug_add_log_function(device_log,NULL,NULL);
}
#endif

static gboolean audio_message(GstBus *bus,GstMessage *message,gpointer direction)
{
    (void) bus;
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    const GstStructure *event=gst_message_get_structure(message);
    if (GST_MESSAGE_TYPE(message)==GST_MESSAGE_APPLICATION &&
        event && gst_structure_has_name(event,"bizlink-microphone-sample"))
        SIPE_LOG_INFO_NOFORMAT("GStreamer: first microphone samples captured");
#endif
    if (GST_MESSAGE_TYPE(message)==GST_MESSAGE_ERROR) {
        GError *error=NULL;
        gchar *debug=NULL;
        gst_message_parse_error(message,&error,&debug);
        gchar *detail=g_strdup_printf("%s (%s): %s%s%.512s",(const char *)direction,
                                      GST_OBJECT_NAME(GST_MESSAGE_SRC(message)),
                                      error ? error->message : "unknown error",
                                      debug ? " — " : "", debug ? debug : "");
        report_audio_error(detail);
        g_free(detail);
        g_free(debug);
        g_clear_error(&error);
    }
    return G_SOURCE_CONTINUE;
}

static guint watch_audio(GstElement *pipe,const char *direction)
{
    if (!pipe) return 0;
    GstBus *bus=gst_element_get_bus(pipe);
    guint watch=gst_bus_add_watch(bus,audio_message,(gpointer)direction);
    gst_object_unref(bus);
    return watch;
}

#ifdef SFB_TEST_DEVICES
static gint microphoneProblems;
static void microphone_problem(void) { g_atomic_int_inc(&microphoneProblems); }
#else
static sfb_client *current;
static void microphone_problem(void)
{
    if (!current) return;
#ifdef _WIN32
    if (g_atomic_int_get(&denied)) {
        sfb_emit(current,SFB_EV_NOTIFY_ERROR,"Windows does not let BizLink use the microphone",
                 "The other person does not hear you. Allow desktop apps to use the microphone, then call again.",
                 NULL,NULL,SFB_HELP_MICROPHONE,0,NULL);
        return;
    }
#endif
    sfb_emit(current,SFB_EV_NOTIFY_ERROR,"No access to the microphone",
                 "The other person does not hear you. Check the microphone in the system sound and privacy settings.",
                 NULL,NULL,0,0,NULL);
}
#endif

#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
static void wave_frame(void *ctx,const int16_t *pcm,size_t samples)
{
    struct sfb_audio *a=ctx;
    // A blocked microphone may "work" and give silence: the level tells it apart.
    if (a->wave_frames<=250) {
        for (size_t i=0;i<samples;++i) a->wave_peak=MAX(a->wave_peak,ABS((int)pcm[i]));
        if (++a->wave_frames==250) SIPE_LOG_INFO("waveIn: peak level %d in the first 5 s",a->wave_peak);
    }
    if (g_atomic_int_get(&a->muted)) {
        static const int16_t silence[SFB_AUDIO_MAX_FRAME];
        pcm=silence;
    }
    a->send(a->ctx,pcm,samples);
}
static void wave_log(void *ctx,const char *text) { (void) ctx; SIPE_LOG_INFO("%s",text); }
static gboolean wave_lost_idle(gpointer unused) { (void) unused; microphone_problem(); return G_SOURCE_REMOVE; }
static void wave_lost(void *ctx)
{
    const struct sfb_audio *a=ctx;
    wave_log(ctx,"waveIn: the microphone is gone");
    if (a->alone) return;
    g_idle_add(wave_lost_idle,NULL);
}
#endif

static gboolean capture_message(GstBus *bus,GstMessage *message,gpointer ctx);

static void close_microphone(struct sfb_audio *a)
{
    if (a->capture_watch) g_source_remove(a->capture_watch);
    a->capture_watch=0;
    stop(a->capture);
    a->capture=NULL;
    a->filled=0;
}

// Opens the next microphone source that starts. It may still fail later: see capture_message.
static void open_microphone(struct sfb_audio *a)
{
    while (a->microphone<G_N_ELEMENTS(microphones)) {
        const char *source=microphones[a->microphone++];
        char *desc=g_strdup_printf("%s ! audioconvert ! audioresample ! "
            "audio/x-raw,format=S16LE,channels=1,layout=interleaved,rate=%u ! "
            "appsink name=capture emit-signals=true sync=false",source,a->rate);
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
        SIPE_LOG_INFO("GStreamer: microphone through %s",source);
        a->logged_capture=FALSE;
#endif
        a->capture=pipeline(desc);
        g_free(desc);
        if (a->capture) {
            GstBus *bus=gst_element_get_bus(a->capture);
            a->capture_watch=gst_bus_add_watch(bus,capture_message,a);
            gst_object_unref(bus);
        }
        if (start(a->capture,G_CALLBACK(audio_sample),a)) return;
        close_microphone(a);
    }
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    static const struct wave_in_calls calls={wave_frame,wave_log,wave_lost};
    a->wave_frames=0; a->wave_peak=0;
    if (!a->wave) a->wave=wave_in_open(a->rate,&calls,a);
    if (a->wave) return;
#endif
    // The call goes on: the other person is still heard.
    if (!a->alone) microphone_problem();
}

static gboolean capture_message(GstBus *bus,GstMessage *message,gpointer ctx)
{
    struct sfb_audio *a=ctx;
    audio_message(bus,message,"microphone");
    if (GST_MESSAGE_TYPE(message)!=GST_MESSAGE_ERROR) return G_SOURCE_CONTINUE;
    a->capture_watch=0;   // this watch ends with the return below
    close_microphone(a);
    open_microphone(a);
    return G_SOURCE_REMOVE;
}

struct sfb_audio *sfb_audio_start(unsigned rate,sfb_audio_capture_cb cb,void *ctx,const char **err)
{
    struct sfb_audio *a=g_new0(struct sfb_audio,1);
    a->send=cb; a->ctx=ctx; a->length=rate/50*2; a->rate=rate;
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    log_devices();
#endif
    char *playback=g_strdup_printf("appsrc name=play is-live=true format=time do-timestamp=true max-buffers=10 "
        "leaky-type=downstream caps=audio/x-raw,format=S16LE,channels=1,layout=interleaved,rate=%u ! "
        "audioconvert ! audioresample ! " AUDIO_OUT,rate);
    a->playback=pipeline(playback);
    g_free(playback);
    if (a->playback) a->play=gst_bin_get_by_name(GST_BIN(a->playback),"play");
    a->playback_watch=watch_audio(a->playback,"speakers");
    if (a->length>sizeof(a->pcm) || !start(a->playback,NULL,NULL)) {
        *err="GStreamer: could not open the sound device";
        sfb_audio_stop(a);
        return NULL;
    }
    open_microphone(a);
    return a;
}
struct sfb_audio *gst_microphone_start(unsigned rate,sfb_audio_capture_cb cb,void *ctx)
{
    gst_init(NULL,NULL);
    struct sfb_audio *a=g_new0(struct sfb_audio,1);
    a->send=cb; a->ctx=ctx; a->length=rate/50*2; a->rate=rate; a->alone=TRUE;
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    log_devices();
#endif
    open_microphone(a);
    return a;
}
void sfb_audio_stop(struct sfb_audio *a)
{
    if (!a) return;
    close_microphone(a);
#if defined(_WIN32) && !defined(SFB_TEST_DEVICES)
    wave_in_close(a->wave);
#endif
    if (a->playback_watch) g_source_remove(a->playback_watch);
    stop(a->playback);
    if (a->play) gst_object_unref(a->play);
    g_free(a);
}
unsigned sfb_audio_underruns(const struct sfb_audio *a) { return 0; }
void sfb_audio_set_muted(struct sfb_audio *a,bool muted) { if (a) g_atomic_int_set(&a->muted,muted); }
void sfb_audio_play(struct sfb_audio *a,const int16_t *pcm,size_t n)
{
    if (!a) return;
    GstBuffer *buf=gst_buffer_new_allocate(NULL,n*2,NULL);
    gst_buffer_fill(buf,0,pcm,n*2);
    gst_app_src_push_buffer(GST_APP_SRC(a->play),buf);
}

struct video {
    void *call;
#ifdef HAVE_PORTAL
    XdpSession *session;
    GCancellable *request;
    int remote;
#endif
    GstElement *sender,*receiver,*play;
    // A screen over RDP comes as whole pictures. Under the lock.
    guint8 *pixels;
    gsize size;
    int width,height;
    gboolean fresh;
    // Our screen over RDP: whole pictures go out, and the other person may control it.
    gboolean whole;               // on the capture thread
    volatile gint sent_width,sent_height;
    struct hands *hands;          // while the user allows it
#ifdef HAVE_PORTAL
    gboolean remote_desktop;      // the session takes a mouse and a keyboard
    guint stream;
    int area_width,area_height;
#endif
};
static GMutex lock;
static GHashTable *streams;
#ifdef SFB_TEST_DEVICES
static sfb_client *current;
#endif

static GstFlowReturn video_sample(GstAppSink *sink,struct video *v)
{
    GstSample *sample=gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_EOS;
    GstBuffer *buf=gst_sample_get_buffer(sample);
    GstMapInfo m;
    if (gst_buffer_map(buf,&m,GST_MAP_READ)) {
        sfb_video_send(current,v->call,m.data,m.size,(guint32)(g_get_monotonic_time()*9/100));
        gst_buffer_unmap(buf,&m);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

static GstFlowReturn picture_sample(GstAppSink *sink,struct video *v)
{
    GstSample *sample=gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_EOS;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (gst_video_info_from_caps(&info,gst_sample_get_caps(sample)) &&
        gst_video_frame_map(&frame,&info,gst_sample_get_buffer(sample),GST_MAP_READ)) {
        const int w=GST_VIDEO_FRAME_WIDTH(&frame),h=GST_VIDEO_FRAME_HEIGHT(&frame);
        g_atomic_int_set(&v->sent_width,w);
        g_atomic_int_set(&v->sent_height,h);
        sfb_screen_frame(current,v->call,GST_VIDEO_FRAME_PLANE_DATA(&frame,0),
                         GST_VIDEO_FRAME_PLANE_STRIDE(&frame,0),w,h);
        gst_video_frame_unmap(&frame);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

// Which of the two ways the screen takes can change at any time: the encoder rests meanwhile.
static GstPadProbeReturn choose_way(GstPad *pad,GstPadProbeInfo *info,gpointer ctx)
{
    struct video *v=ctx;
    const gboolean whole=sfb_screen_over_rdp(v->call);
    if (whole!=v->whole) {
        GstElement *tee=gst_pad_get_parent_element(pad);
        GstObject *bin=tee?gst_element_get_parent(tee):NULL;
        const char *names[]={"encoded","whole"};
        for (int i=0;bin && i<2;++i) {
            GstElement *gate=gst_bin_get_by_name(GST_BIN(bin),names[i]);
            g_object_set(gate,"drop",i?!whole:whole,NULL);
            gst_object_unref(gate);
        }
        if (bin) gst_object_unref(bin);
        if (tee) gst_object_unref(tee);
        v->whole=whole;
    }
    return GST_PAD_PROBE_OK;
}

// What the person who controls our screen does. Comes on a thread that must not wait.
struct deed { void *call; int kind,x,y,value; };
static gboolean act(gpointer data)
{
    const struct deed *d=data;
    struct video *v=streams?g_hash_table_lookup(streams,d->call):NULL;
    const int w=v?g_atomic_int_get(&v->sent_width):0,h=v?g_atomic_int_get(&v->sent_height):0;
    if (v && v->hands && w>0 && h>0)
        hands_act(v->hands,d->kind,(d->x+0.5)/w,(d->y+0.5)/h,d->value,d->x);
    return G_SOURCE_REMOVE;
}
static void done_to_screen(void *ctx,void *call,int kind,int x,int y,int value)
{
    (void) ctx;
    struct deed *d=g_new(struct deed,1);
    *d=(struct deed){call,kind,x,y,value};
    g_idle_add_full(G_PRIORITY_DEFAULT,act,d,g_free);
}

static bool may_control;
void gst_offer_control(bool offered) { may_control=offered; }
bool gst_let_control(void *call,bool let)
{
    struct video *v=streams?g_hash_table_lookup(streams,call):NULL;
    if (!v) return false;
    if (!let) { hands_close(v->hands); v->hands=NULL; return true; }
    if (v->hands) return true;
#ifdef HAVE_PORTAL
    if (v->session) {
        if (v->remote_desktop) v->hands=hands_open_portal(v->session,v->stream,v->area_width,v->area_height);
        return v->hands!=NULL;
    }
#endif
    v->hands=hands_open();
    return v->hands!=NULL;
}

static void receive(void *ctx,void *call,sfb_video_kind kind,const uint8_t *data,size_t len,unsigned w,unsigned h)
{
    g_mutex_lock(&lock);
    if (kind==SFB_VIDEO_PIXELS) {
        struct video *v=streams?g_hash_table_lookup(streams,call):NULL;
        if (v && len==(size_t)w*h*4) {
            if (v->size!=len) {
                g_free(v->pixels);
                v->pixels=g_try_malloc(len);
                v->size=v->pixels?len:0;
            }
            if (v->pixels) memcpy(v->pixels,data,len);
            v->width=w; v->height=h;
            v->fresh=v->pixels!=NULL;
        }
        g_mutex_unlock(&lock);
        return;
    }
    if (kind!=SFB_VIDEO_FRAME) { g_mutex_unlock(&lock); return; }
    struct video *v=streams?g_hash_table_lookup(streams,call):NULL;
    GstElement *play=v && v->play?gst_object_ref(v->play):NULL;
    g_mutex_unlock(&lock);
    if (!play) return;
    // Convert length-prefixed AVCC to Annex B without changing NAL payloads.
    GstBuffer *buf=gst_buffer_new_allocate(NULL,len,NULL);
    size_t i=0;
    while (len-i>=4) {
        guint32 n; memcpy(&n,data+i,sizeof n); n=GUINT32_FROM_BE(n);
        if (!n || n>len-i-4) break;
        gst_buffer_fill(buf,i,"\0\0\0\1",4);
        gst_buffer_fill(buf,i+4,data+i+4,n);
        i+=4+n;
    }
    if (i==len) gst_app_src_push_buffer(GST_APP_SRC(play),buf);
    else gst_buffer_unref(buf);
    gst_object_unref(play);
}

static void destroy(gpointer value)
{
    struct video *v=value;
    stop(v->sender); stop(v->receiver);
    hands_close(v->hands);
#ifdef HAVE_PORTAL
    if (v->request) {
        g_cancellable_cancel(v->request);
        g_object_unref(v->request);
    }
    if (v->session) {
        g_signal_handlers_disconnect_by_data(v->session,v);
        xdp_session_close(v->session);
        g_object_unref(v->session);
    }
    if (v->remote>=0) close(v->remote);
#endif
    if (v->play) gst_object_unref(v->play);
    g_free(v->pixels);
    g_free(v);
}

void gst_session(sfb_client *client)
{
    if (client) gst_init(NULL,NULL);
    g_mutex_lock(&lock);
    GHashTable *old=streams;
    streams=client?g_hash_table_new_full(NULL,NULL,NULL,destroy):NULL;
    g_mutex_unlock(&lock);
    if (old) g_hash_table_unref(old);
    current=client;
    if (client) {
        sfb_video_set_sink(client,receive,NULL);
        sfb_screen_set_input(client,done_to_screen,NULL);
    }
}

static gst_screen_callback screen_callback;
static void *screen_context;
void gst_on_screen(gst_screen_callback callback,void *context)
{
    screen_callback=callback;
    screen_context=context;
}
static void screen_shown(struct video *v,int area,int x,int y)
{
    if (screen_callback) screen_callback(screen_context,v->call,area,x,y);
}

#define ENCODER(size) "videoconvert ! videoscale ! videorate ! video/x-raw,format=I420," size ",framerate=15/1 ! " \
    "x264enc tune=zerolatency speed-preset=ultrafast key-int-max=30 bitrate=900 ! h264parse config-interval=-1 ! " \
    "video/x-h264,profile=constrained-baseline,stream-format=avc,alignment=au ! " \
    "appsink name=capture emit-signals=true sync=false"
// The camera is also shown to the user.
#define CAMERA " ! videoconvert ! tee name=camera " \
    "camera. ! queue max-size-buffers=2 leaky=downstream ! " ENCODER("width=640,height=360") " async=false " \
    "camera. ! queue max-size-buffers=1 leaky=downstream ! videoconvert ! videoscale ! " \
    "video/x-raw,format=BGRA,width=640,height=360 ! appsink name=preview sync=false async=false max-buffers=1 drop=true"
// A screen goes as video or, over RDP, as it is.
#define SCREEN " ! videoconvert ! videorate ! video/x-raw,format=BGRx,framerate=15/1 ! tee name=ways " \
    "ways. ! valve name=encoded ! queue max-size-buffers=2 leaky=downstream ! " ENCODER("width=1280,height=720") " async=false " \
    "ways. ! valve name=whole drop=true ! queue max-size-buffers=1 leaky=downstream ! " \
    "appsink name=picture emit-signals=true sync=false async=false max-buffers=1 drop=true"

static bool send_video(struct video *v,const char *source,bool screen)
{
    char *desc=g_strconcat(source,screen?SCREEN:CAMERA,NULL);
    v->sender=pipeline(desc);
    g_free(desc);
    v->whole=FALSE;
    if (v->sender && screen) {
        GstElement *sink=gst_bin_get_by_name(GST_BIN(v->sender),"picture");
        g_signal_connect(sink,"new-sample",G_CALLBACK(picture_sample),v);
        gst_object_unref(sink);
        GstElement *tee=gst_bin_get_by_name(GST_BIN(v->sender),"ways");
        GstPad *pad=gst_element_get_static_pad(tee,"sink");
        gst_pad_add_probe(pad,GST_PAD_PROBE_TYPE_BUFFER,choose_way,v,NULL);
        gst_object_unref(pad);
        gst_object_unref(tee);
    }
    if (start(v->sender,G_CALLBACK(video_sample),v)) return true;
    stop(v->sender); v->sender=NULL;
    return false;
}

#ifdef HAVE_PORTAL
// Portal completion runs on the same main context as call teardown.
// Hold the cancellation token independently, never retain a freed call.
struct selection { struct video *video; GCancellable *token; bool control; };
static void release_selection(struct selection *s)
{
    g_object_unref(s->token);
    g_free(s);
}

static void portal_closed(XdpSession *session,struct video *v)
{
    if (current) sfb_call_hangup(current,v->call);
}

static void portal_started(GObject *obj,GAsyncResult *result,gpointer ctx)
{
    struct selection *s=ctx;
    gboolean ok=xdp_session_start_finish(XDP_SESSION(obj),result,NULL);
    if (!g_cancellable_is_cancelled(s->token)) {
        struct video *v=s->video;
        GVariant *list=ok?xdp_session_get_streams(v->session):NULL;
        gboolean running=FALSE;
        v->remote_desktop=ok && xdp_session_get_session_type(v->session)==XDP_SESSION_REMOTE_DESKTOP;
        if (list && g_variant_n_children(list)==1) {
            guint node;
            GVariant *about;
            g_variant_get_child(list,0,"(u@a{sv})",&node,&about);
            // 1 is a monitor, 2 a window. Without a position it is the main one.
            guint type=1;
            int x=0,y=0;
            g_variant_lookup(about,"source_type","u",&type);
            gboolean placed=g_variant_lookup(about,"position","(ii)",&x,&y);
            v->stream=node;
            g_variant_lookup(about,"size","(ii)",&v->area_width,&v->area_height);
            g_variant_unref(about);
            v->remote=xdp_session_open_pipewire_remote(v->session);
            if (v->remote>=0) {
                char *source=g_strdup_printf("pipewiresrc fd=%d path=%u do-timestamp=true keepalive-time=1000",v->remote,node);
                running=send_video(v,source,true);
                g_free(source);
                if (running) screen_shown(v,type==2?GST_SCREEN_WINDOW:placed?GST_SCREEN_MONITOR:GST_SCREEN_PRIMARY,x,y);
            }
        }
        if (!running) sfb_call_hangup(current,v->call);
    }
    release_selection(s);
}

static void portal_created(GObject *obj,GAsyncResult *result,gpointer ctx);
static void ask_portal(XdpPortal *portal,struct selection *s,bool control)
{
    s->control=control;
    // A window cannot be controlled: the mouse has a place on a display only.
    if (control)
        xdp_portal_create_remote_desktop_session(portal,XDP_DEVICE_POINTER|XDP_DEVICE_KEYBOARD,XDP_OUTPUT_MONITOR,
            XDP_REMOTE_DESKTOP_FLAG_NONE,XDP_CURSOR_MODE_EMBEDDED,s->token,portal_created,s);
    else
        xdp_portal_create_screencast_session(portal,XDP_OUTPUT_MONITOR|XDP_OUTPUT_WINDOW,
            XDP_SCREENCAST_FLAG_NONE,XDP_CURSOR_MODE_EMBEDDED,XDP_PERSIST_MODE_NONE,
            NULL,s->token,portal_created,s);
}

static void portal_created(GObject *obj,GAsyncResult *result,gpointer ctx)
{
    struct selection *s=ctx;
    XdpSession *session=s->control?xdp_portal_create_remote_desktop_session_finish(XDP_PORTAL(obj),result,NULL)
                                  :xdp_portal_create_screencast_session_finish(XDP_PORTAL(obj),result,NULL);
    if (g_cancellable_is_cancelled(s->token)) {
        if (session) { xdp_session_close(session); g_object_unref(session); }
    } else if (session) {
        s->video->session=session;
        g_signal_connect(session,"closed",G_CALLBACK(portal_closed),s->video);
        xdp_session_start(session,NULL,s->token,portal_started,s);
        return;
    } else if (s->control) {   // a desktop without it can still show the screen
        ask_portal(XDP_PORTAL(obj),s,false);
        return;
    } else sfb_call_hangup(current,s->video->call);
    release_selection(s);
}

static bool start_portal(struct video *v)
{
    if (v->request) return true;
    XdpPortal *portal=xdp_portal_new();
    if (!portal) return false;
    v->request=g_cancellable_new();
    struct selection *s=g_new0(struct selection,1);
    s->video=v; s->token=g_object_ref(v->request);
    ask_portal(portal,s,may_control);
    g_object_unref(portal);
    return true;
}
#endif

// The newest picture of an appsink, if there is one.
static bool take_sample(GstElement *bin,const char *name,gst_frame_callback callback,void *context)
{
    GstElement *sink=bin?gst_bin_get_by_name(GST_BIN(bin),name):NULL;
    if (!sink) return false;
    GstSample *sample=gst_app_sink_try_pull_sample(GST_APP_SINK(sink),0);
    gst_object_unref(sink);
    if (!sample) return false;
    GstVideoInfo info;
    GstVideoFrame frame;
    const bool shown=gst_video_info_from_caps(&info,gst_sample_get_caps(sample)) &&
        gst_video_frame_map(&frame,&info,gst_sample_get_buffer(sample),GST_MAP_READ);
    if (shown) {
        callback(context,GST_VIDEO_FRAME_PLANE_DATA(&frame,0),
                 GST_VIDEO_FRAME_WIDTH(&frame),GST_VIDEO_FRAME_HEIGHT(&frame),
                 GST_VIDEO_FRAME_PLANE_STRIDE(&frame,0));
        gst_video_frame_unmap(&frame);
    }
    gst_sample_unref(sample);
    return shown;
}

void gst_take_preview_frame(void *call,gst_frame_callback callback,void *context)
{
    struct video *v=streams?g_hash_table_lookup(streams,call):NULL;
    if (v) take_sample(v->sender,"preview",callback,context);
}

void gst_take_video_frame(void *call,gst_frame_callback callback,void *context,bool again)
{
    if (!streams) return;
    struct video *v=g_hash_table_lookup(streams,call);
    if (!v) return;
    g_mutex_lock(&lock);
    const bool pixels=v->pixels && (v->fresh || again);
    if (pixels) callback(context,v->pixels,v->width,v->height,v->width*4);
    v->fresh=FALSE;
    g_mutex_unlock(&lock);
    if (pixels || !take_sample(v->receiver,"decoded",callback,context)) return;
    // The screen has gone over to the video.
    g_mutex_lock(&lock);
    g_clear_pointer(&v->pixels,g_free);
    v->size=0;
    g_mutex_unlock(&lock);
}

bool gst_video_control(void *call,int action)
{
    if (!streams) return false;
    g_mutex_lock(&lock);
    bool added=false;
    struct video *v=g_hash_table_lookup(streams,call);
    if (!action) {
        g_hash_table_steal(streams,call);
        g_mutex_unlock(&lock);
        if (v) destroy(v);
        return true;
    }
    if (action==5) {   // their camera is off: the last picture is not kept for the next one
        g_mutex_unlock(&lock);
        GstElement *sink=v && v->receiver?gst_bin_get_by_name(GST_BIN(v->receiver),"decoded"):NULL;
        if (sink) {
            GstSample *old=gst_app_sink_try_pull_sample(GST_APP_SINK(sink),0);
            if (old) gst_sample_unref(old);
            gst_object_unref(sink);
        }
        return true;
    }
    if (!v) {
        v=g_new0(struct video,1); v->call=call;
#ifdef HAVE_PORTAL
        v->remote=-1;
#endif
        g_hash_table_insert(streams,call,v);
        added=true;
    }
    g_mutex_unlock(&lock);
    // What was drawn before there was a place for it: a still screen is not drawn again.
    if (added && action!=3) sfb_video_request_keyframe(current,call);
    if (action==4) { stop(v->sender); v->sender=NULL; return true; }
    if (action!=3 && !v->receiver) {
        v->receiver=pipeline("appsrc name=play is-live=true format=time do-timestamp=true max-buffers=8 leaky-type=downstream caps=video/x-h264,stream-format=byte-stream,alignment=au ! h264parse ! avdec_h264 ! videoconvert ! " VIDEO_OUT " sync=false");
        if (!start(v->receiver,NULL,NULL)) { stop(v->receiver); v->receiver=NULL; return false; }
        g_mutex_lock(&lock);
        v->play=gst_bin_get_by_name(GST_BIN(v->receiver),"play");
        g_mutex_unlock(&lock);
    }
    if (action==1 || v->sender) return true;
#ifdef _WIN32
    const char *desktop="d3d11screencapturesrc ! d3d11download";
    const int area=GST_SCREEN_PRIMARY;
#else
    if (action==3 && g_getenv("WAYLAND_DISPLAY")) {
#ifdef HAVE_PORTAL
        return start_portal(v);
#else
        return false;
#endif
    }
    if (action==3 && !g_getenv("DISPLAY")) return false;
    const char *desktop="ximagesrc use-damage=false";
    const int area=GST_SCREEN_DESKTOP;
#endif
    if (!send_video(v,action==3?desktop:VIDEO_IN,action==3)) return false;
    if (action==3) screen_shown(v,area,0,0);
    return true;
}
