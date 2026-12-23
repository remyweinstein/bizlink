/* What the tests of RDP use of dispatch, on GLib: the default context runs on a
 * thread of its own, the test on another one. GPLv2+. */
#pragma once
#include "media-queue.h"

static gpointer test_loop(gpointer unused)
{
	(void) unused;
	g_main_loop_run(g_main_loop_new(NULL, FALSE));
	return NULL;
}

static inline dispatch_queue_t test_queue(void)
{
	g_thread_new("queue", test_loop, NULL);
	return NULL;
}
#define dispatch_queue_create(name, kind) test_queue()

static inline void test_sync(dispatch_block_t block)
{
	GAsyncQueue *done = g_async_queue_new();
	media_queue_add(^{ block(); g_async_queue_push(done, done); });
	g_async_queue_pop(done);
	g_async_queue_unref(done);
}
#define dispatch_sync(q, ...) test_sync(__VA_ARGS__)

#define DISPATCH_TIME_NOW 0
#undef dispatch_semaphore_wait
#define dispatch_semaphore_wait(s, ns) (g_async_queue_timeout_pop(s, (guint64) (ns) / 1000) ? 0 : 1)
