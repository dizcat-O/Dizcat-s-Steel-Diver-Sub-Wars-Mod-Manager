/* Device side helpers: HTTPS download (libcurl + mbedtls, CA bundle in romfs) and the game's romfs. */
#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>
#include "../core/manager.h"

int net_init(void);
void net_exit(void);

/* progress(ctx, received, total) may return non-zero to cancel */
typedef int (*NetProgress)(void *ctx, double received, double total);
int net_get(const char *url, uint8_t **buf, size_t *len, size_t max_len, NetProgress cb, void *ctx, char *err, size_t errsz);

/* mounts the romfs of the update and of the base game; NULL when the game is not installed on the SD card */
GameFs *game_open(void);
int game_source(void);                          /* 0 none, 1 mounted from the installed titles, 2 SD folder 3ds/SDSWModManager/game */
const char *game_status(void);                  /* one line for the screen: what worked, error codes otherwise */
void game_close(GameFs *g);
const char *game_title_hex(void);               /* title id of the installed game (any region), 16 hex digits */
const char *game_code(void);                    /* its product code, e.g. CTR-N-JNUP, or "" when none was found */

#endif
