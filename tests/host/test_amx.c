/* amx_apply_ops on a real game script; the output is compared with the Python implementation by tests/test_amx.py */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../app/source/core/amx.h"
#include "../../app/source/core/fsutil.h"

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: test_amx <ops.json> <in.amx> <out.amx>\n"); return 2; }
    uint8_t *j, *in; size_t jl, il;
    if (fsu_read_file(argv[1], &j, &jl) || fsu_read_file(argv[2], &in, &il)) { fprintf(stderr, "cannot read\n"); return 2; }
    char err[200];
    JVal *ops = json_parse((const char *)j, jl, err, sizeof err);
    if (!ops) { fprintf(stderr, "json: %s\n", err); return 2; }
    uint8_t *out; size_t ol;
    int n = amx_apply_ops(in, il, ops, &out, &ol, err, sizeof err);
    printf("changed %d\n", n);
    if (n < 0) { printf("error: %s\n", err); return 1; }
    if (n > 0 && fsu_write_file(argv[3], out, ol)) return 2;
    return 0;
}
