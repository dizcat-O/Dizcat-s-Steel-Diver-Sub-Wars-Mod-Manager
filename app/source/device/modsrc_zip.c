/* .sdmod (zip) backend for ModSrc, built on minizip (devkitPro 3ds-zlib). */
#include "../core/manager.h"
#include <minizip/unzip.h>
#include <stdlib.h>
#include <string.h>

typedef struct { unzFile uf; } ZipCtx;

static int zip_read(void *c, const char *name, uint8_t **buf, size_t *len) {
    ZipCtx *z = (ZipCtx *)c;
    if (unzLocateFile(z->uf, name, 0) != UNZ_OK) return -1;
    unz_file_info64 fi;
    if (unzGetCurrentFileInfo64(z->uf, &fi, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK) return -2;
    if (fi.uncompressed_size > 64u * 1024u * 1024u) return -3;
    uint8_t *b = (uint8_t *)malloc(fi.uncompressed_size ? (size_t)fi.uncompressed_size : 1);
    if (!b) return -4;
    if (unzOpenCurrentFile(z->uf) != UNZ_OK) { free(b); return -5; }
    size_t got = 0;
    while (got < fi.uncompressed_size) {
        int r = unzReadCurrentFile(z->uf, b + got, (unsigned)(fi.uncompressed_size - got));
        if (r <= 0) break;
        got += (size_t)r;
    }
    unzCloseCurrentFile(z->uf);
    if (got != fi.uncompressed_size) { free(b); return -6; }
    *buf = b;
    *len = got;
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int zip_list(void *c, const char *prefix, char ***names, int *n) {
    ZipCtx *z = (ZipCtx *)c;
    char **v = NULL;
    int cnt = 0, cap = 0;
    size_t pl = strlen(prefix);
    int rc = unzGoToFirstFile(z->uf);
    while (rc == UNZ_OK) {
        char name[512];
        unz_file_info64 fi;
        if (unzGetCurrentFileInfo64(z->uf, &fi, name, sizeof name, NULL, 0, NULL, 0) == UNZ_OK) {
            size_t l = strlen(name);
            if (l && name[l - 1] != '/' && !strncmp(name, prefix, pl)) {
                if (cnt == cap) {
                    cap = cap ? cap * 2 : 32;
                    v = (char **)realloc(v, (size_t)cap * sizeof(char *));
                }
                v[cnt++] = strdup(name);
            }
        }
        rc = unzGoToNextFile(z->uf);
    }
    if (cnt) qsort(v, (size_t)cnt, sizeof(char *), cmp_str);
    *names = v;
    *n = cnt;
    return 0;
}

static void zip_close(void *c) {
    ZipCtx *z = (ZipCtx *)c;
    if (z->uf) unzClose(z->uf);
    free(z);
}

ModSrc *modsrc_open_zip(const char *file) {
    unzFile uf = unzOpen64(file);
    if (!uf) return NULL;
    ModSrc *s = (ModSrc *)calloc(1, sizeof *s);
    ZipCtx *z = (ZipCtx *)calloc(1, sizeof *z);
    if (!s || !z) { free(s); free(z); unzClose(uf); return NULL; }
    z->uf = uf;
    s->read = zip_read; s->list = zip_list; s->close = zip_close; s->ctx = z;
    return s;
}
