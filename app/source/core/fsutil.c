#include "fsutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#include <windows.h>
#define MKDIR(p) _mkdir(p)
#define STAT _stat
#define STAT_T struct _stat
#define S_ISDIR_(m) (((m) & _S_IFMT) == _S_IFDIR)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir((p), 0777)
#define STAT stat
#define STAT_T struct stat
#define S_ISDIR_(m) S_ISDIR(m)
#endif

int fsu_exists(const char *path) { STAT_T st; return STAT(path, &st) == 0; }
int fsu_is_dir(const char *path) { STAT_T st; return STAT(path, &st) == 0 && S_ISDIR_(st.st_mode); }

int fsu_mkdirs(const char *path) {
    char tmp[512];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i < n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            if (i > 0 && tmp[i - 1] == ':') continue;               /* "sdmc:/" or "C:/" */
            tmp[i] = 0;
            if (!fsu_is_dir(tmp)) MKDIR(tmp);
            tmp[i] = '/';
        }
    }
    if (!fsu_is_dir(tmp)) MKDIR(tmp);
    return fsu_is_dir(tmp) ? 0 : -1;
}

int fsu_read_file(const char *path, uint8_t **buf, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 64L * 1024 * 1024) { fclose(f); return -2; }
    uint8_t *b = (uint8_t *)malloc(sz ? (size_t)sz : 1);
    if (!b) { fclose(f); return -3; }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    if ((long)got != sz) { free(b); return -4; }
    *buf = b;
    *len = (size_t)sz;
    return 0;
}

int fsu_write_file(const char *path, const uint8_t *buf, size_t len) {
    char dir[512];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; if (dir[0] && fsu_mkdirs(dir) != 0) return -1; }
    FILE *f = fopen(path, "wb");
    if (!f) return -2;
    size_t w = len ? fwrite(buf, 1, len, f) : 0;
    int rc = fclose(f);
    return (w == len && rc == 0) ? 0 : -3;
}

int fsu_remove(const char *path) { return remove(path); }

int fsu_rmdir_empty(const char *path) {
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

int fsu_list(const char *dir, fsu_name_cb cb, void *ctx) {
#ifdef _WIN32
    char pat[600];
    snprintf(pat, sizeof pat, "%s/*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (cb(fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, ctx)) break;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 0;
#else
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char full[700];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        if (cb(e->d_name, fsu_is_dir(full), ctx)) break;
    }
    closedir(d);
    return 0;
#endif
}

typedef struct { const char *root; const char *rel; fsu_file_cb cb; void *ctx; int stop; } WalkCtx;

static int walk_entry(const char *name, int is_dir, void *vctx) {
    WalkCtx *w = (WalkCtx *)vctx;
    char rel[512];
    if (w->rel[0]) snprintf(rel, sizeof rel, "%s/%s", w->rel, name); else snprintf(rel, sizeof rel, "%s", name);
    if (is_dir) {
        char sub[1024];
        snprintf(sub, sizeof sub, "%s/%s", w->root, rel);
        WalkCtx inner = { w->root, rel, w->cb, w->ctx, 0 };
        (void)sub;
        fsu_list(sub, walk_entry, &inner);
        w->stop = inner.stop;
        return w->stop;
    }
    if (w->cb(rel, w->ctx)) { w->stop = 1; return 1; }
    return 0;
}

int fsu_walk_files(const char *root, const char *rel_dir, fsu_file_cb cb, void *ctx) {
    char dir[1024];
    if (rel_dir && rel_dir[0]) snprintf(dir, sizeof dir, "%s/%s", root, rel_dir); else snprintf(dir, sizeof dir, "%s", root);
    WalkCtx w = { root, rel_dir ? rel_dir : "", cb, ctx, 0 };
    return fsu_list(dir, walk_entry, &w);
}

int fsu_glob_match(const char *p, const char *t) {
    while (*p) {
        if (*p == '*') {
            while (*p == '*') p++;
            if (!*p) return 1;
            for (; *t; t++) if (fsu_glob_match(p, t)) return 1;
            return fsu_glob_match(p, t);
        }
        if (!*t) return 0;
        if (*p != '?' && *p != *t) return 0;
        p++; t++;
    }
    return *t == 0;
}
