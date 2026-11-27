#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void seterr(char *err, size_t n, const char *fmt, const char *a) {
    if (err && n) snprintf(err, n, fmt, a);
}

/* -------------------------------------------------------------- match */

static int node_matches(LxNode *n, const JVal *match) {
    for (size_t i = 0; i < match->n; i++) {
        const char *k = match->keys[i];
        char want[256];
        if (json_scalar_text(match->items[i], want, sizeof want) < 0) return 0;
        if (!strcmp(k, "tag")) {
            if (strcmp(lx_tag(n), want) != 0) return 0;
            continue;
        }
        LxAttr *a = lx_find_attr(n, k);
        if (!a) return 0;
        char have[256];
        lx_decode_value(a, have, sizeof have);
        if (strcmp(have, want) != 0) return 0;
    }
    return 1;
}

typedef struct { LxNode **v; int n, cap; } NodeList;

static int nl_push(NodeList *l, LxNode *n) {
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 16;
        LxNode **nv = (LxNode **)realloc(l->v, (size_t)nc * sizeof(LxNode *));
        if (!nv) return -1;
        l->v = nv; l->cap = nc;
    }
    l->v[l->n++] = n;
    return 0;
}

static void collect(LxNode *parent, const JVal *match, NodeList *out, LxNode ***parents, int *pn) {
    (void)parents; (void)pn;
    for (int i = 0; i < parent->nkids; i++) {
        LxNode *k = parent->kids[i];
        if (node_matches(k, match)) nl_push(out, k);
        collect(k, match, out, NULL, NULL);
    }
}

static int remove_from(LxNode *parent, LxNode *target) {
    for (int i = 0; i < parent->nkids; i++) {
        if (parent->kids[i] == target) return lx_remove_child(parent, target);
        if (remove_from(parent->kids[i], target) == 0) return 0;
    }
    return -1;
}

/* -------------------------------------------------------------- set */

static int type_from_name(const char *t) {
    if (!strcmp(t, "str")) return LX_STR;
    if (!strcmp(t, "int")) return LX_INT;
    if (!strcmp(t, "float")) return LX_FLOAT;
    return -1;
}

static int set_attr(LxNode *n, const char *spec, const char *value, char *err, size_t errsz) {
    char name[96];
    snprintf(name, sizeof name, "%s", spec);
    int tname = -1;
    char *colon = strchr(name, ':');
    if (colon) {
        *colon = 0;
        tname = type_from_name(colon + 1);
        if (tname < 0) { seterr(err, errsz, "unknown type in '%s'", spec); return -1; }
    }
    LxAttr *a = lx_find_attr(n, name);
    int type;
    if (a) {
        type = tname >= 0 ? tname : a->type;
        if (type == LX_BLOB) { seterr(err, errsz, "attribute %s is binary data: ship a replacement file instead", name); return -1; }
    } else {
        if (tname < 0) { seterr(err, errsz, "attribute '%s' does not exist: write name:str / :int / :float to create it", name); return -1; }
        type = tname;
    }
    uint32_t len;
    uint8_t *v = lx_encode_value(type, value, &len);
    if (!v) { seterr(err, errsz, "bad value for attribute %s", name); return -1; }
    int rc = lx_set_attr(n, name, type, v, len);
    free(v);
    if (rc < 0) { seterr(err, errsz, "out of memory setting %s", name); return -1; }
    return 0;
}

/* -------------------------------------------------------------- ops */

int patch_apply_ops(LxDoc *d, const JVal *ops, char *err, size_t errsz) {
    if (!ops || ops->t != J_ARR) { seterr(err, errsz, "%s", "'ops' must be an array"); return -1; }
    for (size_t oi = 0; oi < ops->n; oi++) {
        const JVal *op = ops->items[oi];
        const JVal *match = json_get(op, "match");
        static const JVal empty = { J_OBJ, 0, 0, NULL, NULL, NULL, 0 };
        if (!match) match = &empty;
        NodeList found = { 0 };
        collect(&d->doc, match, &found, NULL, NULL);
        if (found.n == 0 && !json_bool(json_get(op, "optional"), 0)) {
            char what[160] = "";
            const JVal *tag = json_get(match, "tag");
            snprintf(what, sizeof what, "tag=%s", json_str(tag, "*"));
            for (size_t k = 0; k < match->n && strlen(what) < 100; k++)
                if (strcmp(match->keys[k], "tag")) { char t[64] = ""; json_scalar_text(match->items[k], t, sizeof t); snprintf(what + strlen(what), sizeof what - strlen(what), " %s=%s", match->keys[k], t); }
            seterr(err, errsz, "nothing matches %s", what);
            free(found.v);
            return -1;
        }
        const JVal *set = json_get(op, "set"), *del = json_get(op, "delete"), *add = json_get(op, "add_child");
        for (int i = 0; i < found.n; i++) {
            LxNode *n = found.v[i];
            if (set && set->t == J_OBJ) {
                for (size_t k = 0; k < set->n; k++) {
                    char val[512];
                    if (json_scalar_text(set->items[k], val, sizeof val) < 0) { seterr(err, errsz, "value of '%s' must be a string or a number", set->keys[k]); free(found.v); return -1; }
                    if (set_attr(n, set->keys[k], val, err, errsz) < 0) { free(found.v); return -1; }
                }
            }
            if (del && del->t == J_ARR) for (size_t k = 0; k < del->n; k++) lx_del_attr(n, json_str(del->items[k], ""));
            if (add && add->t == J_OBJ) {
                LxNode *c = lx_add_child(n);
                const char *tag = json_str(json_get(add, "tag"), "");
                if (!c || !*tag) { seterr(err, errsz, "%s", "add_child needs a tag"); free(found.v); return -1; }
                lx_set_attr(c, tag, LX_TAG, (const uint8_t *)"", 0);
                const JVal *attrs = json_get(add, "attrs");
                if (attrs && attrs->t == J_OBJ) {
                    for (size_t k = 0; k < attrs->n; k++) {
                        char val[512];
                        if (json_scalar_text(attrs->items[k], val, sizeof val) < 0) continue;
                        char nm[96];
                        snprintf(nm, sizeof nm, "%s", attrs->keys[k]);
                        int type = LX_STR;
                        char *colon = strchr(nm, ':');
                        if (colon) { *colon = 0; int t = type_from_name(colon + 1); if (t >= 0) type = t; }
                        uint32_t len;
                        uint8_t *v = lx_encode_value(type, val, &len);
                        if (v) { lx_set_attr(c, nm, type, v, len); free(v); }
                    }
                }
            }
        }
        if (json_bool(json_get(op, "remove"), 0)) for (int i = 0; i < found.n; i++) remove_from(&d->doc, found.v[i]);
        free(found.v);
    }
    return 0;
}
