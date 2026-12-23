/* GPLv2+ */
#pragma once
#include "csipe.h"
#include <gio/gio.h>

const char *activity(int64_t value);
int sign_in_client(char **argv, int argc, gboolean from_stdin, gboolean kerberos,
                   sfb_event_cb event, gpointer ctx, sfb_client **out);
