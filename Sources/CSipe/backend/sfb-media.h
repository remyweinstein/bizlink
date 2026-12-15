/* Media backend helpers for the file transfer backend. GPLv2+. */
#ifndef SFB_MEDIA_H
#define SFB_MEDIA_H

struct sipe_file_transfer;

/* Feed buffered data-channel bytes of the transfer's stream to the core. */
void sfb_media_ft_pump(sfb_client *c, struct sipe_file_transfer *ft);
/* Hang up the media call that carries the transfer. */
void sfb_media_ft_hangup(sfb_client *c, struct sipe_file_transfer *ft);

#endif
