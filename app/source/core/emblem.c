#include "emblem.h"
#include "lmxb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void morton8(int i, int *x, int *y) {
    *x = (i & 1) | ((i & 4) >> 1) | ((i & 16) >> 2);
    *y = ((i & 2) >> 1) | ((i & 8) >> 2) | ((i & 32) >> 3);
}

/* the texture element is the first element that has a "data" attribute */
static LxNode *texture_node(LxNode *n) {
    if (lx_find_attr(n, "data")) return n;
    for (int i = 0; i < n->nkids; i++) {
        LxNode *k = texture_node(n->kids[i]);
        if (k) return k;
    }
    return NULL;
}

int emblem_rgba_from_bxml(const uint8_t *bxml, size_t len, uint8_t rgba[EMBLEM_W * EMBLEM_H * 4], char *err, size_t errsz) {
    LxDoc *d = lx_parse(bxml, len, err, errsz);
    if (!d) return -1;
    int rc = -1;
    LxNode *n = texture_node(&d->doc);
    LxAttr *fmt = n ? lx_find_attr(n, "format") : NULL, *data = n ? lx_find_attr(n, "data") : NULL;
    if (!fmt || !data || fmt->vlen < 4 || memcmp(fmt->val, "rgba", 4) != 0 || data->vlen != EMBLEM_W * EMBLEM_H * 2) {
        snprintf(err, errsz, "not a 32x32 RGBA5551 emblem texture");
        goto out;
    }
    /* 8x8 tiles, Morton order inside a tile, tiles left to right then top to bottom, top row first (as the game stores them) */
    const uint8_t *p = data->val;
    for (int ty = 0; ty < EMBLEM_H; ty += 8)
        for (int tx = 0; tx < EMBLEM_W; tx += 8)
            for (int i = 0; i < 64; i++) {
                int x, y;
                morton8(i, &x, &y);
                unsigned v = (unsigned)p[0] | ((unsigned)p[1] << 8);
                p += 2;
                unsigned r = (v >> 11) & 31, g = (v >> 6) & 31, b = (v >> 1) & 31;
                uint8_t *o = rgba + ((ty + y) * EMBLEM_W + tx + x) * 4;
                o[0] = (uint8_t)((r << 3) | (r >> 2));
                o[1] = (uint8_t)((g << 3) | (g >> 2));
                o[2] = (uint8_t)((b << 3) | (b >> 2));
                o[3] = (v & 1) ? 255 : 0;
            }
    rc = 0;
out:
    lx_free(d);
    return rc;
}

int emblem_rgba_from_game(GameFs *g, const char *rel, uint8_t rgba[EMBLEM_W * EMBLEM_H * 4], char *err, size_t errsz) {
    uint8_t *b;
    size_t n;
    if (!g) { snprintf(err, errsz, "the game's files are not available"); return -1; }
    if (g->read(g->ctx, rel, &b, &n) != 0) { snprintf(err, errsz, "game file not found: %s", rel); return -1; }
    int rc = emblem_rgba_from_bxml(b, n, rgba, err, errsz);
    free(b);
    return rc;
}

void emblem_to_gray(uint8_t rgba[EMBLEM_W * EMBLEM_H * 4]) {
    for (int i = 0; i < EMBLEM_W * EMBLEM_H; i++) {
        uint8_t *p = rgba + i * 4;
        uint8_t l = (uint8_t)(((unsigned)p[0] + p[1] + p[2]) / 3);
        p[0] = p[1] = p[2] = l;
    }
}

/* one 16x32 half as the game's LA8 layout: byte 0 alpha, byte 1 luminance, rows stored bottom first */
static void encode_half(const uint8_t *rgba, int x0, uint8_t out[16 * 32 * 2]) {
    int pos = 0;
    for (int ty = 0; ty < 32; ty += 8)
        for (int tx = 0; tx < 16; tx += 8)
            for (int i = 0; i < 64; i++) {
                int x, y;
                morton8(i, &x, &y);
                int row = 31 - (ty + y), col = x0 + tx + x;
                const uint8_t *p = rgba + (row * EMBLEM_W + col) * 4;
                out[pos++] = p[3];
                out[pos++] = (uint8_t)(((unsigned)p[0] + p[1] + p[2]) / 3);
            }
}

int emblem_build_halves(GameFs *g, const char *template_rel, const uint8_t rgba[EMBLEM_W * EMBLEM_H * 4],
                        uint8_t **left, size_t *llen, uint8_t **right, size_t *rlen, char *err, size_t errsz) {
    uint8_t *tb;
    size_t tn;
    *left = *right = NULL;
    if (!g || g->read(g->ctx, template_rel, &tb, &tn) != 0) { snprintf(err, errsz, "game file not found: %s", template_rel); return -1; }
    int rc = -1;
    for (int side = 0; side < 2; side++) {
        LxDoc *d = lx_parse(tb, tn, err, errsz);
        if (!d) break;
        LxNode *n = texture_node(&d->doc);
        LxAttr *data = n ? lx_find_attr(n, "data") : NULL;
        if (!data || data->vlen != 16 * 32 * 2) { snprintf(err, errsz, "%s is not a 16x32 LA texture", template_rel); lx_free(d); break; }
        uint8_t half[16 * 32 * 2];
        encode_half(rgba, side ? 16 : 0, half);
        lx_set_attr(n, "data", LX_BLOB, half, sizeof half);
        size_t ol;
        uint8_t *ob = lx_serialize(d, &ol);
        lx_free(d);
        if (!ob) { snprintf(err, errsz, "out of memory"); break; }
        if (side) { *right = ob; *rlen = ol; rc = 0; } else { *left = ob; *llen = ol; }
    }
    free(tb);
    if (rc != 0) { free(*left); *left = NULL; }
    return rc;
}
