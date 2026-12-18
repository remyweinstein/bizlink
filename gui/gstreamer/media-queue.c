// GPLv2+
#include "media-queue.h"

static GMutex lock;
static GQueue pending=G_QUEUE_INIT;

void media_queue_drain(void)
{
    for (;;) {
        g_mutex_lock(&lock);
        dispatch_block_t action=g_queue_pop_head(&pending);
        g_mutex_unlock(&lock);
        if (!action) break;
        action();
        Block_release(action);
    }
}
static gboolean pump(gpointer unused)
{
    media_queue_drain();
    return G_SOURCE_REMOVE;
}
void media_queue_add(dispatch_block_t action)
{
    g_mutex_lock(&lock);
    if (g_queue_is_empty(&pending)) g_idle_add_full(G_PRIORITY_DEFAULT,pump,NULL,NULL);
    g_queue_push_tail(&pending,Block_copy(action));
    g_mutex_unlock(&lock);
}
