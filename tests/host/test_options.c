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
    CHECK(mu >= 0 && l.items[mu].meta.nopt == 1 && l.items[mu].meta.opt[0].nch == 5 && !l.items[mu].meta.opt[0].on_hull && l.items[mu].meta.opt[0].ch[0].empty && l.items[mu].meta.opt[0].ch[1].remote, "title-music: empty default + remote tracks, not on the hull");
    ModItem *it = &l.items[mi];
    int gear = -1, mario = -1;
    for (int c = 0; c < it->meta.opt[0].nch; c++) {
        if (!strcmp(it->meta.opt[0].ch[c].id, "gear")) gear = c;
        if (!strcmp(it->meta.opt[0].ch[c].id, "mario")) mario = c;
    }
    CHECK(it->meta.nopt == 1 && it->meta.opt[0].nch == 41 && gear >= 0 && mario >= 0, "options parsed (%d, %d)", it->meta.nopt, it->meta.opt[0].nch);
    CHECK(!strcmp(it->meta.opt[0].ch[mario].game, "textures/decal_30.bxml") && !strcmp(it->meta.opt[0].em_left, "textures/embl.bxml"), "game emblem choice parsed");
    it->enabled = 1;
    it->sel[0] = gear;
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
    CHECK(m2 >= 0 && l2.items[m2].sel[0] == gear && l2.items[m2].enabled, "choice and enabled flag restored");
    /* a game emblem: built from the game's own texture, the result is compared with the Python tool by tests/test_emblem.py */
    it->sel[0] = mario;
    CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &written) == 0, "apply with a game emblem: %s", err);
    snprintf(p, sizeof p, "%s/textures/embr.bxml", ov);
    CHECK(fsu_read_file(p, &a, &na) == 0 && na == 1408, "game emblem halves written");
    {
        char cp[900];
        snprintf(cp, sizeof cp, "%s/mario_embl.bxml", argv[4]);
        snprintf(p, sizeof p, "%s/textures/embl.bxml", ov);
        if (fsu_read_file(p, &a, &na) == 0) fsu_write_file(cp, a, na);
        snprintf(cp, sizeof cp, "%s/mario_embr.bxml", argv[4]);
        snprintf(p, sizeof p, "%s/textures/embr.bxml", ov);
        if (fsu_read_file(p, &a, &na) == 0) fsu_write_file(cp, a, na);
    }
    it->sel[0] = gear;
    /* remote choices: refused until downloaded, then written to the overlay, verified by hash */
    {
        char dl[700], cp[900], asset[900];
        snprintf(dl, sizeof dl, "%s/downloads", argv[4]);
        mgr_set_download_dir(dl);
        ModItem *tm = &l.items[mu];
        tm->enabled = 1;
        tm->sel[0] = 1;
        int w2 = 0;
        CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &w2) != 0 && strstr(err, "not downloaded"), "an undownloaded remote choice is refused: %s", err);
        const char *base = strrchr(tm->meta.opt[0].ch[1].rurl, '/') + 1;
        snprintf(asset, sizeof asset, "%s/../assets/title-music/%s", argv[3], base);
        mgr_remote_cache_path(&tm->meta, 0, 1, cp, sizeof cp);
        uint8_t *ab; size_t al;
        CHECK(fsu_read_file(asset, &ab, &al) == 0 && al == tm->meta.opt[0].ch[1].rsize, "the store asset exists with the announced size");
        fsu_write_file(cp, ab, al);
        CHECK(mgr_remote_cached(&tm->meta, 0, 1), "cache recognised");
        CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &w2) == 0, "apply with the downloaded track: %s", err);
        snprintf(p, sizeof p, "%s/audiores/stream/Title_lr.n.327.dspadpcm.bcstm", ov);
        uint8_t *ob; size_t ol;
        CHECK(fsu_read_file(p, &ob, &ol) == 0 && ol == al && !memcmp(ob, ab, al), "the track is in the overlay");
        ab[100] ^= 0xFF;                                         /* a damaged download is refused and removed */
        fsu_write_file(cp, ab, al);
        CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &w2) != 0 && strstr(err, "damaged"), "a damaged download is refused: %s", err);
        tm->sel[0] = 0;                                          /* the "empty" default adds nothing */
        CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &w2) == 0, "empty choice applies: %s", err);
        snprintf(p, sizeof p, "%s/audiores/stream/Title_lr.n.327.dspadpcm.bcstm", ov);
        CHECK(fsu_read_file(p, &ob, &ol) != 0, "nothing of the music is left in the overlay");
    }
    mgr_free(&l); mgr_free(&l2);
    gamefs_close(g);
    printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails ? 1 : 0;
}
