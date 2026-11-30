/* The game's own emblems (textures/decal_NN.bxml: 32x32 RGBA5551, an unused feature of the game) turned into the two
 * 16x32 luminance+alpha textures the submarine hull uses for the win streak digits. Nothing of the game is shipped: the
 * pictures are read from the player's own game files when the mod is applied (and when the chooser shows them). */
#ifndef SDMM_EMBLEM_H
#define SDMM_EMBLEM_H

#include <stddef.h>
#include <stdint.h>
#include "manager.h"

#define EMBLEM_W 32
#define EMBLEM_H 32

/* textures/decal_NN.bxml -> 32x32 RGBA8888, top row first. 0 on success. */
int emblem_rgba_from_bxml(const uint8_t *bxml, size_t len, uint8_t rgba[EMBLEM_W * EMBLEM_H * 4], char *err, size_t errsz);
int emblem_rgba_from_game(GameFs *g, const char *rel, uint8_t rgba[EMBLEM_W * EMBLEM_H * 4], char *err, size_t errsz);

/* the hull shows luminance only: what the player will see (grey shades), for the chooser */
void emblem_to_gray(uint8_t rgba[EMBLEM_W * EMBLEM_H * 4]);

/* left and right halves as hull textures, using the game's digit texture (template_rel) as the container */
int emblem_build_halves(GameFs *g, const char *template_rel, const uint8_t rgba[EMBLEM_W * EMBLEM_H * 4],
                        uint8_t **left, size_t *llen, uint8_t **right, size_t *rlen, char *err, size_t errsz);

#endif
