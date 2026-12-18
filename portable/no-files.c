/* GPLv2+. SIPE frees offers when backend_private stays NULL. */
#include "sfb-private.h"

void sipe_backend_ft_incoming(struct sipe_core_public *pub, struct sipe_file_transfer *ft,
	const gchar *who, const gchar *name, gsize size) { ft->backend_private = NULL; }
void sipe_backend_ft_outgoing(struct sipe_core_public *pub, struct sipe_file_transfer *ft,
	const gchar *who, const gchar *name) { ft->backend_private = NULL; }
void sipe_backend_ft_start(struct sipe_file_transfer *ft, struct sipe_backend_fd *fd,
	const char *ip, unsigned port) {}
void sipe_backend_ft_error(struct sipe_file_transfer *ft, const gchar *msg) {}
const gchar *sipe_backend_ft_get_error(struct sipe_file_transfer *ft) { return "Files disabled"; }
void sipe_backend_ft_cancel_local(struct sipe_file_transfer *ft) {}
void sipe_backend_ft_cancel_remote(struct sipe_file_transfer *ft) {}
void sipe_backend_ft_deallocate(struct sipe_file_transfer *ft) {}
void sipe_backend_ft_set_completed(struct sipe_file_transfer *ft) {}
gssize sipe_backend_ft_read(struct sipe_file_transfer *ft, guchar *data, gsize size) { return -1; }
gssize sipe_backend_ft_write(struct sipe_file_transfer *ft, const guchar *data, gsize size) { return -1; }
gboolean sipe_backend_ft_is_incoming(struct sipe_file_transfer *ft) { return FALSE; }
gboolean sipe_backend_fd_is_valid(struct sipe_backend_fd *fd) { return FALSE; }
void sipe_backend_fd_free(struct sipe_backend_fd *fd) {}

/* No calls in this build, so never presenting. With calls, sfb-media.c answers. */
#include "sipe-appshare.h"
sipe_appshare_role sipe_appshare_get_role(struct sipe_media_call *call) { return SIPE_APPSHARE_ROLE_NONE; }
