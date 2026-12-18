// Single-context, non-blocking byte channel between SIPE and file I/O. GPLv2+
#pragma once
#include <glib.h>
gboolean channel_new(int ends[2]);
void channel_close(int fd);
gssize channel_read(int fd, void *data, gsize length);
gssize channel_write(int fd, const void *data, gsize length);
int channel_available(int fd);
GSource *channel_watch(int fd);
