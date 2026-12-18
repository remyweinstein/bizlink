// Both ends live on the GLib main context. No OS descriptors or worker threads.
#include "channel.h"
#include <errno.h>
#include <string.h>

typedef struct {
    guint8 bytes[262144];
    gsize head, size;
    gboolean closed[2];
} Channel;

static GHashTable *channels;
static guint next=2;
static Channel *lookup(int fd)
{
    return channels ? g_hash_table_lookup(channels,GINT_TO_POINTER(fd)) : NULL;
}

gboolean channel_new(int ends[2])
{
    if (!channels) channels=g_hash_table_new(NULL,NULL);
    while (lookup(next) || lookup(next+1)) next=next>=G_MAXINT-1?2:next+2;
    Channel *c=g_new0(Channel,1);
    for (int i=0;i<2;++i) {
        ends[i]=next+i;
        g_hash_table_insert(channels,GINT_TO_POINTER(ends[i]),c);
    }
    next=next>=G_MAXINT-1?2:next+2;
    return TRUE;
}

void channel_close(int fd)
{
    Channel *c=lookup(fd);
    if (!c) return;
    g_hash_table_remove(channels,GINT_TO_POINTER(fd));
    c->closed[fd&1]=TRUE;
    if (c->closed[0] && c->closed[1]) g_free(c);
}

int channel_available(int fd)
{
    Channel *c=lookup(fd);
    return c?(int)c->size:-1;
}

gssize channel_write(int fd,const void *data,gsize length)
{
    Channel *c=lookup(fd);
    if (!c || !(fd&1) || c->closed[0]) { errno=EPIPE; return -1; }
    if (c->size==sizeof c->bytes) { errno=EAGAIN; return -1; }
    gsize pos=(c->head+c->size)%sizeof c->bytes;
    gsize n=MIN(length,MIN(sizeof c->bytes-pos,sizeof c->bytes-c->size));
    memcpy(c->bytes+pos,data,n);
    c->size+=n;
    return n;
}

gssize channel_read(int fd,void *data,gsize length)
{
    Channel *c=lookup(fd);
    if (!c || (fd&1)) { errno=EBADF; return -1; }
    if (!c->size && !c->closed[1]) { errno=EAGAIN; return -1; }
    gsize n=MIN(length,MIN(c->size,sizeof c->bytes-c->head));
    memcpy(data,c->bytes+c->head,n);
    c->head=(c->head+n)%sizeof c->bytes;
    c->size-=n;
    return n;
}

typedef struct { GSource source; int fd; } Watch;
static gboolean ready(GSource *src)
{
    int fd=((Watch*)src)->fd;
    Channel *c=lookup(fd);
    if (!c) return FALSE;
    if (fd&1) return c->closed[0] || c->size<sizeof c->bytes;
    return c->closed[1] || c->size>0;
}
static gboolean prepare(GSource *src,int *timeout) { *timeout=-1; return ready(src); }
static gboolean dispatch(GSource *src,GSourceFunc cb,gpointer ctx) { return cb(ctx); }
GSource *channel_watch(int fd)
{
    static GSourceFuncs funcs={prepare,ready,dispatch};
    Watch *w=(Watch*)g_source_new(&funcs,sizeof(Watch));
    w->fd=fd;
    return &w->source;
}
