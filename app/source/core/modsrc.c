/* Mod sources (folder backend) and the game file system (folder roots). */
#include "manager.h"
#include "fsutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void names_free(char **names, int n) {
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

typedef struct { char **v; int n, cap; const char *prefix; } NameAcc;

static int acc_add(NameAcc *a, const char *s) {
    if (a->n == a->cap) {
        int nc = a->cap ? a->cap * 2 : 32;
        char **nv = (char **)realloc(a->v, (size_t)nc * sizeof(char *));
        if (!nv) return -1;
        a->v = nv; a->cap = nc;
    }
    a->v[a->n] = strdup(s);
    if (!a->v[a->n]) return -1;
    a->n++;
    return 0;
}

/* ------------------------------------------------------------------ folder mod */

typedef struct { char dir[300]; } DirCtx;

static int dir_read(void *c, const char *name, uint8_t **buf, size_t *len) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", ((DirCtx *)c)->dir, name);
    return fsu_read_file(p, buf, len);
}

static int dir_collect(const char *rel, void *vctx) {
    NameAcc *a = (NameAcc *)vctx;
    if (!strncmp(rel, a->prefix, strlen(a->prefix))) acc_add(a, rel);
    return 0;
}

static int dir_list(void *c, const char *prefix, char ***names, int *n) {
    NameAcc a = { NULL, 0, 0, prefix };
    fsu_walk_files(((DirCtx *)c)->dir, "", dir_collect, &a);
    if (a.n) qsort(a.v, (size_t)a.n, sizeof(char *), cmp_str);
    *names = a.v;
    *n = a.n;
    return 0;
}

static void dir_close(void *c) { free(c); }

ModSrc *modsrc_open_dir(const char *dir) {
    if (!fsu_is_dir(dir)) return NULL;
    ModSrc *s = (ModSrc *)calloc(1, sizeof *s);
    DirCtx *c = (DirCtx *)calloc(1, sizeof *c);
    if (!s || !c) { free(s); free(c); return NULL; }
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    s->read = dir_read; s->list = dir_list; s->close = dir_close; s->ctx = c;
    return s;
}

#ifndef SDMM_HAVE_ZIP
ModSrc *modsrc_open_zip(const char *file) { (void)file; return NULL; }
#endif

ModSrc *modsrc_open(const char *path) {
    if (fsu_is_dir(path)) return modsrc_open_dir(path);
    size_t l = strlen(path);
    if (l > 6 && !strcmp(path + l - 6, ".sdmod")) return modsrc_open_zip(path);
    return NULL;
}

void modsrc_close(ModSrc *s) {
    if (!s) return;
    if (s->close) s->close(s->ctx);
    free(s);
}

/* ------------------------------------------------------------------ game files */

typedef struct { char roots[4][200]; int n; } GameCtx;

static int game_read(void *c, const char *rel, uint8_t **buf, size_t *len) {
    GameCtx *g = (GameCtx *)c;
    for (int i = 0; i < g->n; i++) {
        char p[700];
        snprintf(p, sizeof p, "%s/%s", g->roots[i], rel);
        if (fsu_exists(p)) return fsu_read_file(p, buf, len);
    }
    return -1;
}

typedef struct { NameAcc acc; const char *pattern; } GlobCtx;

static int glob_visit(const char *rel, void *vctx) {
    GlobCtx *g = (GlobCtx *)vctx;
    if (!fsu_glob_match(g->pattern, rel)) return 0;
    for (int i = 0; i < g->acc.n; i++) if (!strcmp(g->acc.v[i], rel)) return 0;       /* earlier root wins */
    acc_add(&g->acc, rel);
    return 0;
}

static int game_glob(void *c, const char *pattern, char ***rels, int *n) {
    GameCtx *g = (GameCtx *)c;
    /* only walk the folder that can contain matches: the pattern up to the last '/' before the first wildcard */
    char base[300] = "";
    const char *w = strpbrk(pattern, "*?");
    if (w) {
        size_t len = (size_t)(w - pattern);
        while (len > 0 && pattern[len - 1] != '/') len--;
        if (len > 0) { memcpy(base, pattern, len - 1); base[len - 1] = 0; }
    } else {
        const char *sl = strrchr(pattern, '/');
        if (sl) { memcpy(base, pattern, (size_t)(sl - pattern)); base[sl - pattern] = 0; }
    }
    GlobCtx gc = { { NULL, 0, 0, NULL }, pattern };
    for (int i = 0; i < g->n; i++) fsu_walk_files(g->roots[i], base, glob_visit, &gc);
    if (gc.acc.n) qsort(gc.acc.v, (size_t)gc.acc.n, sizeof(char *), cmp_str);
    *rels = gc.acc.v;
    *n = gc.acc.n;
    return 0;
}

GameFs *gamefs_open_dirs(const char *const *roots, int nroots) {
    GameFs *g = (GameFs *)calloc(1, sizeof *g);
    GameCtx *c = (GameCtx *)calloc(1, sizeof *c);
    if (!g || !c) { free(g); free(c); return NULL; }
    for (int i = 0; i < nroots && i < 4; i++) { snprintf(c->roots[c->n], sizeof c->roots[0], "%s", roots[i]); c->n++; }
    g->read = game_read; g->glob = game_glob; g->ctx = c;
    return g;
}

void gamefs_close(GameFs *g) {
    if (!g) return;
    free(g->ctx);
    free(g);
}
