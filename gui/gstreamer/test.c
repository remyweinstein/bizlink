// Device-free checks for the Qt media backend. GPLv2+
#include "media-queue.h"
#include "sfb-audio.h"
#include <errno.h>
#include <string.h>

int main(void)
{
    int ends[2];
    g_assert_true(channel_new(ends));
    int r=ends[0], w=ends[1];
    static guint8 input[300000],output[300000];
    for (gsize i=0;i<sizeof input;i++) input[i]=(i*73)%251;
    g_assert_cmpint(channel_read(r,output,1),==,-1);
    g_assert_cmpint(errno,==,EAGAIN);
    gssize n=channel_write(w,input,sizeof input);
    g_assert_cmpint(n,>,0);
    g_assert_cmpint(n,<,sizeof input);
    g_assert_cmpint(channel_write(w,input,1),==,-1);
    g_assert_cmpint(errno,==,EAGAIN);
    g_assert_cmpint(channel_read(r,output,50000),==,50000);
    g_assert_cmpint(channel_write(w,input+n,sizeof input-n),==,sizeof input-n);
    channel_close(w);
    __block gsize pos=50000;
    __block gboolean eof=FALSE;
    dispatch_source_t src=media_source(G_IO_IN,r);
    dispatch_source_set_event_handler(src,^{
        gssize got=channel_read(r,output+pos,MIN(sizeof output-pos,8192));
        g_assert_cmpint(got,>=,0);
        if (!got) { eof=TRUE; dispatch_source_cancel(src); }
        pos+=got;
    });
    dispatch_source_set_cancel_handler(src,^{ channel_close(r); });
    dispatch_resume(src);
    while (!eof) g_main_context_iteration(NULL,TRUE);
    dispatch_release(src);
    g_assert_cmpmem(input,sizeof input,output,pos);
    g_assert_cmpint(channel_available(r),==,-1);
    g_assert_true(channel_new(ends));
    channel_close(ends[0]);
    g_assert_cmpint(channel_write(ends[1],input,1),==,-1);
    g_assert_cmpint(errno,==,EPIPE);
    channel_close(ends[1]);
    __block int order=0;
    media_queue_add(^{ order=1; });
    media_queue_add(^{ g_assert_cmpint(order,==,1); order=2; });
    media_queue_drain();
    g_assert_cmpint(order,==,2);
    for (int i=-30000;i<=30000;i+=137) {
        g_assert_cmpint(ABS(i-sfb_g711_ulaw_decode(sfb_g711_ulaw_encode(i))),<,600);
        g_assert_cmpint(ABS(i-sfb_g711_alaw_decode(sfb_g711_alaw_encode(i))),<,600);
    }
    return 0;
}
