/* Vitei LMXB binary XML (.bxml) reader / writer. Same rules as tools/sdmod/lmxb.py (see docs/GAME_DATA.md). */
#ifndef LMXB_H
#define LMXB_H

#include <stddef.h>
#include <stdint.h>

enum { LX_TAG = 1, LX_BLOB = 2, LX_STR = 3, LX_INT = 5, LX_FLOAT = 7 };

typedef struct { int type; char *name; uint8_t *val; uint32_t vlen; } LxAttr;

typedef struct LxNode {
    LxAttr *attrs; int nattr, capattr;
    struct LxNode **kids; int nkids, capkids;
} LxNode;

typedef struct {
    LxNode doc;              /* document node: its attrs and the top level elements (kids) */
    uint32_t version;
} LxDoc;

LxDoc *lx_parse(const uint8_t *b, size_t len, char *err, size_t errsz);
uint8_t *lx_serialize(const LxDoc *d, size_t *out_len);      /* malloc'ed */
void lx_free(LxDoc *d);

const char *lx_tag(const LxNode *n);                         /* element tag name or "" */
LxAttr *lx_find_attr(LxNode *n, const char *name);
int lx_set_attr(LxNode *n, const char *name, int type, const uint8_t *val, uint32_t vlen);   /* add or replace (copies) */
int lx_del_attr(LxNode *n, const char *name);
LxNode *lx_add_child(LxNode *parent);                        /* appends an empty node */
int lx_remove_child(LxNode *parent, LxNode *child);          /* frees child */

/* typed text <-> bytes, as patches use them. decode: text written into out (returns length). */
int lx_decode_value(const LxAttr *a, char *out, size_t cap);
uint8_t *lx_encode_value(int type, const char *text, uint32_t *out_len);   /* malloc'ed or NULL on bad text */

#endif
