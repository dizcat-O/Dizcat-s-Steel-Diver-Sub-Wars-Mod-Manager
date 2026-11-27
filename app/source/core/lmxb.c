#include "lmxb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ helpers */

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t crc32_buf(const uint8_t *p, size_t n) {
    static uint32_t t[256];
    static int ready;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
            t[i] = c;
        }
        ready = 1;
    }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = t[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static char *dupn(const char *s, size_t n) {
    char *d = (char *)malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

static void seterr(char *err, size_t n, const char *msg) { if (err && n) snprintf(err, n, "%s", msg); }

/* ------------------------------------------------------------------ nodes */

static void attr_free(LxAttr *a) { free(a->name); free(a->val); }

static void node_clear(LxNode *n) {
    for (int i = 0; i < n->nattr; i++) attr_free(&n->attrs[i]);
    free(n->attrs);
    for (int i = 0; i < n->nkids; i++) { node_clear(n->kids[i]); free(n->kids[i]); }
    free(n->kids);
    memset(n, 0, sizeof *n);
}

void lx_free(LxDoc *d) { if (d) { node_clear(&d->doc); free(d); } }

static int node_push_attr(LxNode *n, int type, const char *name, size_t nlen, const uint8_t *val, uint32_t vlen) {
    if (n->nattr == n->capattr) {
        int nc = n->capattr ? n->capattr * 2 : 8;
        LxAttr *na = (LxAttr *)realloc(n->attrs, (size_t)nc * sizeof(LxAttr));
        if (!na) return -1;
        n->attrs = na; n->capattr = nc;
    }
    LxAttr *a = &n->attrs[n->nattr];
    a->type = type;
    a->name = dupn(name, nlen);
    a->val = (uint8_t *)malloc(vlen ? vlen : 1);
    a->vlen = vlen;
    if (!a->name || !a->val) { free(a->name); free(a->val); return -1; }
    if (vlen) memcpy(a->val, val, vlen);
    n->nattr++;
    return 0;
}

LxNode *lx_add_child(LxNode *p) {
    if (p->nkids == p->capkids) {
        int nc = p->capkids ? p->capkids * 2 : 4;
        LxNode **nk = (LxNode **)realloc(p->kids, (size_t)nc * sizeof(LxNode *));
        if (!nk) return NULL;
        p->kids = nk; p->capkids = nc;
    }
    LxNode *c = (LxNode *)calloc(1, sizeof *c);
    if (!c) return NULL;
    p->kids[p->nkids++] = c;
    return c;
}

int lx_remove_child(LxNode *p, LxNode *child) {
    for (int i = 0; i < p->nkids; i++) {
        if (p->kids[i] == child) {
            node_clear(child);
            free(child);
            memmove(&p->kids[i], &p->kids[i + 1], (size_t)(p->nkids - i - 1) * sizeof(LxNode *));
            p->nkids--;
            return 0;
        }
    }
    return -1;
}

const char *lx_tag(const LxNode *n) { return (n->nattr && n->attrs[0].type == LX_TAG) ? n->attrs[0].name : ""; }

LxAttr *lx_find_attr(LxNode *n, const char *name) {
    for (int i = 0; i < n->nattr; i++) if (!strcmp(n->attrs[i].name, name)) return &n->attrs[i];
    return NULL;
}

int lx_set_attr(LxNode *n, const char *name, int type, const uint8_t *val, uint32_t vlen) {
    LxAttr *a = lx_find_attr(n, name);
    if (!a) return node_push_attr(n, type, name, strlen(name), val, vlen);
    uint8_t *nv = (uint8_t *)malloc(vlen ? vlen : 1);
    if (!nv) return -1;
    if (vlen) memcpy(nv, val, vlen);
    free(a->val);
    a->val = nv; a->vlen = vlen; a->type = type;
    return 0;
}

int lx_del_attr(LxNode *n, const char *name) {
    for (int i = 0; i < n->nattr; i++) {
        if (!strcmp(n->attrs[i].name, name)) {
            attr_free(&n->attrs[i]);
            memmove(&n->attrs[i], &n->attrs[i + 1], (size_t)(n->nattr - i - 1) * sizeof(LxAttr));
            n->nattr--;
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ parse */

typedef struct { const uint8_t *b; size_t len; } Src;

static int read_attrs(const Src *s, uint32_t off, LxNode *dst) {
    if ((size_t)off + 20 > s->len) return -1;
    uint32_t na = rd32(s->b + off + 12), ao = rd32(s->b + off + 16);
    if (na > 100000 || (size_t)ao + (size_t)na * 24 > s->len) return -1;
    for (uint32_t i = 0; i < na; i++) {
        const uint8_t *r = s->b + ao + (size_t)i * 24;
        uint32_t t = rd32(r), no = rd32(r + 8), nl = rd32(r + 12), vo = rd32(r + 16), vl = rd32(r + 20);
        if (nl == 0 || (size_t)no + nl > s->len || (size_t)vo + vl > s->len) return -1;
        if (node_push_attr(dst, (int)t, (const char *)s->b + no, nl - 1, s->b + vo, vl) < 0) return -1;
    }
    return 0;
}

static int read_chain(const Src *s, uint32_t off, LxNode *parent, int depth) {
    if (depth > 64) return -1;
    int guard = 0;
    while (off) {
        if ((size_t)off + 20 > s->len || ++guard > 1000000) return -1;
        uint32_t nxt = rd32(s->b + off + 4), child = rd32(s->b + off + 8);
        LxNode *n = lx_add_child(parent);
        if (!n || read_attrs(s, off, n) < 0) return -1;
        if (child && read_chain(s, child, n, depth + 1) < 0) return -1;
        off = nxt;
    }
    return 0;
}

LxDoc *lx_parse(const uint8_t *b, size_t len, char *err, size_t errsz) {
    if (len < 0x20 || memcmp(b, "LMXB", 4) != 0) { seterr(err, errsz, "not an LMXB file"); return NULL; }
    LxDoc *d = (LxDoc *)calloc(1, sizeof *d);
    if (!d) { seterr(err, errsz, "out of memory"); return NULL; }
    d->version = rd32(b + 4);
    uint32_t doc_off = rd32(b + 8);
    Src s = { b, len };
    if ((size_t)doc_off + 20 > len) { seterr(err, errsz, "bad document node"); free(d); return NULL; }
    uint32_t first = rd32(b + doc_off + 8);
    if (read_attrs(&s, doc_off, &d->doc) < 0 || read_chain(&s, first, &d->doc, 0) < 0) {
        seterr(err, errsz, "corrupt LMXB structure");
        lx_free(d);
        return NULL;
    }
    return d;
}

/* ------------------------------------------------------------------ serialize */

typedef struct { const LxNode *n; int parent; } Flat;

typedef struct { uint8_t *d; size_t n, cap; } Buf;

static int buf_reserve(Buf *b, size_t extra) {
    if (b->n + extra > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        while (nc < b->n + extra) nc *= 2;
        uint8_t *p = (uint8_t *)realloc(b->d, nc);
        if (!p) return -1;
        b->d = p; b->cap = nc;
    }
    return 0;
}

static int buf_zero(Buf *b, size_t n) { if (buf_reserve(b, n) < 0) return -1; memset(b->d + b->n, 0, n); b->n += n; return 0; }
static int buf_add(Buf *b, const uint8_t *p, size_t n) { if (buf_reserve(b, n) < 0) return -1; if (n) memcpy(b->d + b->n, p, n); b->n += n; return 0; }

/* identical items that need no padding are stored once: open addressing table of (offset in pool, length) */
typedef struct { uint32_t off, len, used; } Slot;
typedef struct { Slot *s; size_t cap, count; } Seen;

static uint32_t hash_bytes(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}

static int seen_find(const Seen *t, const Buf *pool, const uint8_t *p, uint32_t n, uint32_t *off) {
    if (!t->cap) return 0;
    size_t i = hash_bytes(p, n) & (t->cap - 1);
    while (t->s[i].used) {
        if (t->s[i].len == n && memcmp(pool->d + t->s[i].off, p, n) == 0) { *off = t->s[i].off; return 1; }
        i = (i + 1) & (t->cap - 1);
    }
    return 0;
}

static int seen_add(Seen *t, const Buf *pool, uint32_t off, uint32_t n) {
    if ((t->count + 1) * 2 > t->cap) {
        size_t nc = t->cap ? t->cap * 2 : 256;
        Slot *ns = (Slot *)calloc(nc, sizeof(Slot));
        if (!ns) return -1;
        for (size_t i = 0; i < t->cap; i++) {
            if (!t->s[i].used) continue;
            size_t j = hash_bytes(pool->d + t->s[i].off, t->s[i].len) & (nc - 1);
            while (ns[j].used) j = (j + 1) & (nc - 1);
            ns[j] = t->s[i];
        }
        free(t->s);
        t->s = ns; t->cap = nc;
    }
    size_t i = hash_bytes(pool->d + off, n) & (t->cap - 1);
    while (t->s[i].used) i = (i + 1) & (t->cap - 1);
    t->s[i].off = off; t->s[i].len = n; t->s[i].used = 1;
    t->count++;
    return 0;
}

static size_t align4(size_t n) { return (n + 3) & ~(size_t)3; }
static size_t align_to(size_t n, size_t a) { return (n + a - 1) / a * a; }

static int flatten(const LxNode *n, int parent, Flat **arr, int *cnt, int *cap) {
    if (*cnt == *cap) {
        int nc = *cap ? *cap * 2 : 64;
        Flat *na = (Flat *)realloc(*arr, (size_t)nc * sizeof(Flat));
        if (!na) return -1;
        *arr = na; *cap = nc;
    }
    int me = *cnt;
    (*arr)[me].n = n;
    (*arr)[me].parent = parent;
    (*cnt)++;
    for (int i = 0; i < n->nkids; i++) if (flatten(n->kids[i], me, arr, cnt, cap) < 0) return -1;
    return 0;
}

uint8_t *lx_serialize(const LxDoc *d, size_t *out_len) {
    Flat *flat = NULL;
    int count = 0, cap = 0;
    Buf pool = { 0 }, out = { 0 };
    Seen seen = { 0 };
    uint32_t *noff = NULL, *nxt = NULL, *first = NULL, *aoff = NULL;
    int *last = NULL;
    uint8_t *result = NULL;

    if (flatten(&d->doc, -1, &flat, &count, &cap) < 0) goto done;
    noff = (uint32_t *)malloc((size_t)count * 4); nxt = (uint32_t *)calloc((size_t)count, 4);
    first = (uint32_t *)calloc((size_t)count, 4); aoff = (uint32_t *)malloc((size_t)count * 4);
    last = (int *)malloc((size_t)count * sizeof(int));
    if (!noff || !nxt || !first || !aoff || !last) goto done;
    for (int i = 0; i < count; i++) { noff[i] = 0x0C + 20u * (uint32_t)i; last[i] = -1; }
    for (int i = 1; i < count; i++) {
        int p = flat[i].parent;
        if (last[p] >= 0) nxt[last[p]] = noff[i]; else first[p] = noff[i];
        last[p] = i;
    }
    size_t pos = 0x0C + 20u * (size_t)count;
    int has_blob = 0;
    for (int i = 0; i < count; i++) {
        aoff[i] = (uint32_t)pos;
        pos += 24u * (size_t)flat[i].n->nattr;
        for (int k = 0; k < flat[i].n->nattr; k++) if (flat[i].n->attrs[k].type == LX_BLOB && flat[i].n->attrs[k].vlen) has_blob = 1;
    }
    size_t pool_base = has_blob ? align_to(pos, 128) : pos;
    uint32_t zero4 = (uint32_t)pool_base;

    /* the attribute rows are written after the pool is known: collect them first */
    size_t total_attrs = 0;
    for (int i = 0; i < count; i++) total_attrs += (size_t)flat[i].n->nattr;
    uint32_t *rows = (uint32_t *)malloc(total_attrs * 6 * 4 + 4);
    if (!rows) goto done;
    size_t ri = 0;

#define PUT(DATA, LEN, OUTOFF)                                                                              \
    do {                                                                                                    \
        uint32_t _o;                                                                                        \
        if ((LEN) % 4 == 0 && seen_find(&seen, &pool, (DATA), (uint32_t)(LEN), &_o)) { (OUTOFF) = (uint32_t)(pool_base + _o); } \
        else {                                                                                              \
            uint32_t _p = (uint32_t)pool.n;                                                                 \
            if (buf_add(&pool, (DATA), (LEN)) < 0 || buf_zero(&pool, align4(LEN) - (LEN)) < 0) { free(rows); goto done; } \
            if ((LEN) % 4 == 0 && seen_add(&seen, &pool, _p, (uint32_t)(LEN)) < 0) { free(rows); goto done; } \
            (OUTOFF) = (uint32_t)(pool_base + _p);                                                          \
        }                                                                                                   \
    } while (0)

    for (int i = 0; i < count; i++) {
        const LxNode *n = flat[i].n;
        for (int k = 0; k < n->nattr; k++) {
            const LxAttr *a = &n->attrs[k];
            size_t nl = strlen(a->name) + 1;
            uint32_t no, vo;
            PUT((const uint8_t *)a->name, nl, no);
            if (a->vlen == 0) {
                vo = (uint32_t)pool_base;
            } else if ((a->type == LX_INT || a->type == LX_FLOAT) && a->vlen == 4 && !a->val[0] && !a->val[1] && !a->val[2] && !a->val[3]) {
                vo = zero4;
            } else if (a->type == LX_STR && a->vlen == 1 && a->val[0] == 0) {
                vo = (uint32_t)(pool_base + pool.n);
                zero4 = vo;
                if (buf_zero(&pool, 4) < 0) { free(rows); goto done; }
            } else if (a->type == LX_BLOB) {
                size_t cur = pool_base + pool.n;
                if (buf_zero(&pool, align_to(cur, 128) - cur) < 0) { free(rows); goto done; }
                vo = (uint32_t)(pool_base + pool.n);
                if (buf_add(&pool, a->val, a->vlen) < 0 || buf_zero(&pool, align4(a->vlen) - a->vlen) < 0) { free(rows); goto done; }
            } else {
                PUT(a->val, a->vlen, vo);
            }
            rows[ri * 6 + 0] = (uint32_t)a->type;
            rows[ri * 6 + 1] = crc32_buf((const uint8_t *)a->name, nl - 1);
            rows[ri * 6 + 2] = no;
            rows[ri * 6 + 3] = (uint32_t)nl;
            rows[ri * 6 + 4] = vo;
            rows[ri * 6 + 5] = a->vlen;
            ri++;
        }
    }
#undef PUT

    if (buf_zero(&out, 12) < 0) { free(rows); goto done; }
    memcpy(out.d, "LMXB", 4);
    wr32(out.d + 4, d->version);
    wr32(out.d + 8, 0x0C);
    for (int i = 0; i < count; i++) {
        uint8_t rec[20];
        wr32(rec, flat[i].parent < 0 ? 0 : noff[flat[i].parent]);
        wr32(rec + 4, nxt[i]);
        wr32(rec + 8, first[i]);
        wr32(rec + 12, (uint32_t)flat[i].n->nattr);
        wr32(rec + 16, aoff[i]);
        if (buf_add(&out, rec, 20) < 0) { free(rows); goto done; }
    }
    for (size_t r = 0; r < ri; r++) {
        uint8_t rec[24];
        for (int f = 0; f < 6; f++) wr32(rec + f * 4, rows[r * 6 + (size_t)f]);
        if (buf_add(&out, rec, 24) < 0) { free(rows); goto done; }
    }
    free(rows);
    if (buf_zero(&out, pool_base - out.n) < 0 || buf_add(&out, pool.d, pool.n) < 0) goto done;
    result = out.d;
    *out_len = out.n;
    out.d = NULL;

done:
    free(flat); free(noff); free(nxt); free(first); free(aoff); free(last);
    free(pool.d); free(out.d); free(seen.s);
    return result;
}

/* ------------------------------------------------------------------ typed values */

int lx_decode_value(const LxAttr *a, char *out, size_t cap) {
    if (a->type == LX_STR) {
        size_t n = a->vlen && a->val[a->vlen - 1] == 0 ? a->vlen - 1 : a->vlen;
        return snprintf(out, cap, "%.*s", (int)n, (const char *)a->val);
    }
    size_t w = 0;
    if (cap) out[0] = 0;
    if (a->type == LX_INT || a->type == LX_FLOAT) {
        for (uint32_t i = 0; i + 4 <= a->vlen; i += 4) {
            char t[40];
            if (a->type == LX_INT) snprintf(t, sizeof t, "%d", (int)rd32(a->val + i));
            else { float f; uint32_t u = rd32(a->val + i); memcpy(&f, &u, 4); snprintf(t, sizeof t, "%.9g", (double)f); }
            size_t l = strlen(t);
            if (w + l + 2 >= cap) break;
            if (i) out[w++] = ' ';
            memcpy(out + w, t, l);
            w += l;
            out[w] = 0;
        }
        return (int)w;
    }
    for (uint32_t i = 0; i < a->vlen && w + 3 < cap; i++) w += (size_t)snprintf(out + w, cap - w, "%02x", a->val[i]);
    return (int)w;
}

uint8_t *lx_encode_value(int type, const char *text, uint32_t *out_len) {
    if (type == LX_STR) {
        size_t n = strlen(text);
        uint8_t *p = (uint8_t *)malloc(n + 1);
        if (!p) return NULL;
        memcpy(p, text, n + 1);
        *out_len = (uint32_t)n + 1;
        return p;
    }
    if (type != LX_INT && type != LX_FLOAT) return NULL;
    size_t cnt = 0;
    const char *s = text;
    while (*s) { while (*s == ' ') s++; if (!*s) break; cnt++; while (*s && *s != ' ') s++; }
    uint8_t *p = (uint8_t *)malloc(cnt * 4 + 1);
    if (!p) return NULL;
    s = text;
    for (size_t i = 0; i < cnt; i++) {
        while (*s == ' ') s++;
        char *e;
        if (type == LX_INT) {
            long v = strtol(s, &e, 10);
            wr32(p + i * 4, (uint32_t)(int32_t)v);
        } else {
            float f = (float)strtod(s, &e);
            uint32_t u;
            memcpy(&u, &f, 4);
            wr32(p + i * 4, u);
        }
        if (e == s) { free(p); return NULL; }
        s = e;
    }
    *out_len = (uint32_t)(cnt * 4);
    return p;
}
