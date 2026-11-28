#include "store.h"
#include "mjson.h"
#include "sha256.h"
#include "urlcheck.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void cp(char *dst, size_t n, const JVal *o, const char *k) { snprintf(dst, n, "%s", json_str(json_get(o, k), "")); }

int store_parse(const char *json, size_t len, StoreList *out, char *err, size_t errsz) { return store_parse_ex(json, len, out, err, errsz, 0); }

void store_append(StoreList *dst, StoreList *src, int max) {
    if (!src->e) return;
    StoreEntry *ne = (StoreEntry *)realloc(dst->e, (size_t)(dst->n + src->n + 1) * sizeof(StoreEntry));
    if (!ne) { store_free(src); return; }
    dst->e = ne;
    for (int i = 0; i < src->n && dst->n < max; i++) {
        int dup = 0;
        for (int k = 0; k < dst->n; k++) if (!strcmp(dst->e[k].id, src->e[i].id)) dup = 1;
        if (!dup) dst->e[dst->n++] = src->e[i];
    }
    store_free(src);
}

int store_parse_ex(const char *json, size_t len, StoreList *out, char *err, size_t errsz, int lan_ok) {
    memset(out, 0, sizeof *out);
    JVal *j = json_parse(json, len, err, errsz);
    if (!j) return -1;
    const JVal *mods = json_get(j, "mods");
    const JVal *schema = json_get(j, "schema");
    if (!schema || schema->t != J_NUM || (int)schema->num != 1 || !mods || mods->t != J_ARR) {
        if (err && errsz) snprintf(err, errsz, "unsupported store index");
        json_free(j);
        return -1;
    }
    out->e = (StoreEntry *)calloc(mods->n + 1, sizeof(StoreEntry));
    if (!out->e) { json_free(j); return -1; }
    for (size_t i = 0; i < mods->n; i++) {
        const JVal *m = mods->items[i];
        StoreEntry *e = &out->e[out->n];
        memset(e, 0, sizeof *e);
        cp(e->id, sizeof e->id, m, "id");
        cp(e->name, sizeof e->name, m, "name");
        cp(e->version, sizeof e->version, m, "version");
        cp(e->author, sizeof e->author, m, "author");
        cp(e->desc, sizeof e->desc, m, "description");
        cp(e->url, sizeof e->url, m, "url");
        cp(e->sha256, sizeof e->sha256, m, "sha256");
        cp(e->preview, sizeof e->preview, m, "preview");
        if (!url_allowed(e->preview, lan_ok)) e->preview[0] = 0;
        const JVal *sz = json_get(m, "size");
        e->size = (sz && sz->t == J_NUM && sz->num > 0) ? (uint32_t)sz->num : 0;
        const JVal *ic = json_get(m, "icon");
        e->icon = (ic && ic->t == J_NUM && ic->num >= 0 && ic->num < 36) ? (int)ic->num : -1;
        const JVal *tags = json_get(m, "tags");
        if (tags && tags->t == J_ARR) {
            for (size_t t = 0; t < tags->n; t++) {
                size_t used = strlen(e->tags);
                snprintf(e->tags + used, sizeof e->tags - used, "%s%s", t ? ", " : "", json_str(tags->items[t], ""));
            }
        }
        /* malformed entries are skipped: all fields needed, https only, a real sha256 */
        if (e->id[0] && e->name[0] && e->version[0] && strlen(e->sha256) == 64 && url_allowed(e->url, lan_ok)) out->n++;
    }
    json_free(j);
    return 0;
}

void store_free(StoreList *l) { free(l->e); memset(l, 0, sizeof *l); }

int store_check_package(const StoreEntry *e, const uint8_t *data, size_t len, char *err, size_t errsz) {
    if (e->size && len != e->size) {
        if (err && errsz) snprintf(err, errsz, "size mismatch (%lu, expected %lu)", (unsigned long)len, (unsigned long)e->size);
        return -1;
    }
    char hex[65];
    sha256_hex(data, len, hex);
    if (strcmp(hex, e->sha256) != 0) {
        if (err && errsz) snprintf(err, errsz, "hash mismatch: not the published package");
        return -1;
    }
    return 0;
}

int version_cmp(const char *a, const char *b) {
    for (int i = 0; i < 3; i++) {
        long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}
