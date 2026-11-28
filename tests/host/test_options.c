/* Host test of mod options + script patches: test_options <update romfs> <base romfs> <mods dir with hull-emblem> <work dir> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../app/source/core/fsutil.h"
#include "../../app/source/core/manager.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   line %d\n", __LINE__); } while (0)

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage\n"); return 2; }
    const char *roots[2] = { argv[1], argv[2] };
    GameFs *g = gamefs_open_dirs(roots, 2);
    char state[600], ov[600], err[300], p[900];
    snprintf(state, sizeof state, "%s/state.json", argv[4]);
    snprintf(ov, sizeof ov, "%s/overlay", argv[4]);
    ModList l = { 0 };
    CHECK(mgr_scan(argv[3], state, &l) == 0 && l.n >= 1, "scan");
    int mi = -1;
    for (int i = 0; i < l.n; i++) if (!strcmp(l.items[i].meta.id, "hull-emblem")) mi = i;
    CHECK(mi >= 0 && l.items[mi].valid, "hull-emblem found and valid (%s)", mi >= 0 ? l.items[mi].problem : "?");
    if (mi < 0) return 1;
    int mu = -1;
    for (int i = 0; i < l.n; i++) if (!strcmp(l.items[i].meta.id, "title-music")) mu = i;
    CHECK(mu >= 0 && l.items[mu].valid, "title-music (options only, no romfs/patches) is valid (%s)", mu >= 0 ? l.items[mu].problem : "missing");
    CHECK(mu >= 0 && l.items[mu].meta.nopt == 1 && l.items[mu].meta.opt[0].nch == 4 && !l.items[mu].meta.opt[0].on_hull, "title-music options parsed, not on the hull");
    ModItem *it = &l.items[mi];
    CHECK(it->meta.nopt == 1 && it->meta.opt[0].nch == 10 && !strcmp(it->meta.opt[0].ch[3].id, "gear"), "options parsed (%d, %d)", it->meta.nopt, it->meta.opt[0].nch);
    it->enabled = 1;
    it->sel[0] = 3;
    int written = 0;
    CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &written) == 0, "apply: %s", err);
    snprintf(p, sizeof p, "%s/textures/embl.bxml", ov);
    uint8_t *a, *b; size_t na, nb;
    CHECK(fsu_read_file(p, &a, &na) == 0, "chosen texture written");
    snprintf(p, sizeof p, "%s/hull-emblem/options/emblem/gear/romfs/textures/embl.bxml", argv[3]);
    CHECK(fsu_read_file(p, &b, &nb) == 0 && na == nb && !memcmp(a, b, na), "it is the gear texture");
    snprintf(p, sizeof p, "%s/amx/mode_customize.amx", ov);
    CHECK(fsu_read_file(p, &a, &na) == 0, "script patched");
    snprintf(p, sizeof p, "%s/amx/controls.amx", ov);
    CHECK(fsu_read_file(p, &a, &na) != 0, "untouched script not copied");
    /* the state remembers the choice */
    ModList l2 = { 0 };
    mgr_scan(argv[3], state, &l2);
    int m2 = -1;
    for (int i = 0; i < l2.n; i++) if (!strcmp(l2.items[i].meta.id, "hull-emblem")) m2 = i;
    CHECK(m2 >= 0 && l2.items[m2].sel[0] == 3 && l2.items[m2].enabled, "choice and enabled flag restored");
    mgr_free(&l); mgr_free(&l2);
    gamefs_close(g);
    printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails ? 1 : 0;
}
