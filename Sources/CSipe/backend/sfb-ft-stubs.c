/*
 * Not implemented: listening sockets (legacy TFTP file transfer of
 * OCS 2007 / Lync 2010 clients) and application sharing. Lync 2013+/SfB
 * file transfer runs over the media data channel, see sfb-ft.c. GPLv2+.
 */
#include "sfb-private.h"

struct sipe_backend_listendata *
sipe_backend_network_listen_range(SIPE_UNUSED_PARAMETER unsigned short port_min,
				  SIPE_UNUSED_PARAMETER unsigned short port_max,
				  SIPE_UNUSED_PARAMETER sipe_listen_start_cb listen_cb,
				  SIPE_UNUSED_PARAMETER sipe_client_connected_cb connect_cb,
				  SIPE_UNUSED_PARAMETER gpointer data) { return NULL; }
void sipe_backend_network_listen_cancel(SIPE_UNUSED_PARAMETER struct sipe_backend_listendata *ldata) {}

/* Application sharing through sipe-appshare.c (RDP) is not built. The role
 * the presence code asks for comes from sfb-media.c (screen sharing as video),
 * or from portable/no-files.c in the builds without calls. */
