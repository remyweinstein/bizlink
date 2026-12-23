/* GLib adapter for the subset of dispatch used in SIPE media. GPLv2+.
 * The default context belongs to the GUI thread. Never invoke a deferred
 * operation inline, even if the caller already owns the context. */
#pragma once
#include <Block.h>
#include "channel.h"

typedef void (^dispatch_block_t)(void);
typedef gsize dispatch_once_t;
typedef void *dispatch_queue_t;   // there is one queue: the default context
#define dispatch_once(p,b) do { if (g_once_init_enter(p)) { (b)(); g_once_init_leave(p,1); } } while (0)
typedef GAsyncQueue *dispatch_semaphore_t;
#define dispatch_semaphore_create(n) g_async_queue_new()
#define dispatch_semaphore_wait(q,t) g_async_queue_pop(q)
#define dispatch_semaphore_signal(q) g_async_queue_push(q,GINT_TO_POINTER(1))

void media_queue_drain(void);
void media_queue_add(dispatch_block_t);
#define dispatch_async(q,...) media_queue_add(__VA_ARGS__)
#define NSEC_PER_MSEC 1000000LL
#define NSEC_PER_SEC 1000000000LL
#define dispatch_time(t,ns) (ns)
#define dispatch_after(t,q,...) media_later((t)/NSEC_PER_MSEC,__VA_ARGS__)
static inline gboolean run_later(gpointer p) { ((dispatch_block_t)p)(); return G_SOURCE_REMOVE; }
static inline void media_block_release(gpointer p) { Block_release(p); }
static inline void media_later(guint ms,dispatch_block_t b)
{
    g_timeout_add_full(G_PRIORITY_DEFAULT,ms,run_later,Block_copy(b),media_block_release);
}

typedef struct {
    int fd, kind;
    guint interval, delay, id;
    dispatch_block_t action, cancel;
} *dispatch_source_t;
enum { DISPATCH_SOURCE_TYPE_TIMER=0, DISPATCH_SOURCE_TYPE_READ=G_IO_IN, DISPATCH_SOURCE_TYPE_WRITE=G_IO_OUT };
#define dispatch_source_create(k,fd,m,q) media_source(k,fd)
static inline dispatch_source_t media_source(int kind,int fd)
{
    dispatch_source_t s=g_malloc0(sizeof(*s));
    s->kind=kind; s->fd=fd;
    return s;
}
#define dispatch_source_set_timer(s,d,t,l) do { (s)->delay=(d)/NSEC_PER_MSEC; (s)->interval=(t)/NSEC_PER_MSEC; } while (0)
#define dispatch_source_set_event_handler(s,b) ((s)->action=Block_copy(b))
#define dispatch_source_set_cancel_handler(s,b) ((s)->cancel=Block_copy(b))
static inline gboolean media_run(gpointer p)
{
    // A handler may remove its own source.
    dispatch_block_t action=Block_copy(((dispatch_source_t)p)->action);
    action(); Block_release(action);
    return G_SOURCE_CONTINUE;
}
static inline void dispatch_resume(dispatch_source_t s)
{
    GSource *src=s->kind?channel_watch(s->fd):g_timeout_source_new(s->interval);
    g_source_set_callback(src,media_run,s,NULL);
    if (!s->kind) g_source_set_ready_time(src,g_get_monotonic_time()+s->delay*1000);
    s->id=g_source_attach(src,NULL);
    g_source_unref(src);
}
static inline void dispatch_suspend(dispatch_source_t s)
{
    if (s->id) g_source_remove(s->id);
    s->id=0;
}
static inline void dispatch_source_cancel(dispatch_source_t s)
{
    dispatch_suspend(s);
    if (s->cancel) { s->cancel(); Block_release(s->cancel); }
    Block_release(s->action);
}
#define dispatch_release(p) _Generic((p),dispatch_source_t:g_free,dispatch_semaphore_t:g_async_queue_unref)(p)
