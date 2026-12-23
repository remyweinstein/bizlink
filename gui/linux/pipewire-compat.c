// The bundled PipeWire plugin of GStreamer, which receives the screen under Wayland, does
// not load with the PipeWire of Ubuntu 22.04 for want of this function (new in 1.0).
// PipeWire itself must be that of the system: it loads modules of the system. Only
// gui/linux/AppRun loads this file, on systems older than the one BizLink was built on.
#include <stdint.h>
#include <time.h>

struct pw_stream;
uint64_t pw_stream_get_nsec(struct pw_stream *stream);

uint64_t pw_stream_get_nsec(struct pw_stream *stream)
{
    struct timespec now;
    (void)stream;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}
