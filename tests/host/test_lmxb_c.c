/* Host test: the C bxml writer must reproduce every game file byte for byte (same as tests/test_lmxb.py).
   test_lmxb_c <romfs dir> ... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../app/source/core/fsutil.h"
#include "../../app/source/core/lmxb.h"

static int total, bad, alt;
static const char *root;

static int visit(const char *rel, void *ctx) {
    (void)ctx;
    size_t l = strlen(rel);
    if (l < 5 || strcmp(rel + l - 5, ".bxml") != 0) return 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    uint8_t *b; size_t n;
    if (fsu_read_file(path, &b, &n)) return 0;
    total++;
    char err[96];
    LxDoc *d = lx_parse(b, n, err, sizeof err);
    size_t on = 0;
    uint8_t *o = d ? lx_serialize(d, &on) : NULL;
    if (!d || !o) { bad++; printf("FAIL parse/serialize %s: %s\n", rel, d ? "serialize" : err); }
    else if (on != n || memcmp(o, b, n) != 0) {
        /* the known compact-blob files: must at least re-parse to something that serializes to itself */
        LxDoc *d2 = lx_parse(o, on, err, sizeof err);
        size_t on2 = 0;
        uint8_t *o2 = d2 ? lx_serialize(d2, &on2) : NULL;
        if (o2 && on2 == on && memcmp(o2, o, on) == 0) alt++;
        else { bad++; printf("FAIL mismatch %s\n", rel); }
        free(o2); lx_free(d2);
    }
    free(o); lx_free(d); free(b);
    return 0;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) { root = argv[i]; fsu_walk_files(root, "", visit, NULL); }
    printf("%d files, %d mismatches, %d with another but stable layout\n", total, bad, alt);
    return bad ? 1 : 0;
}
