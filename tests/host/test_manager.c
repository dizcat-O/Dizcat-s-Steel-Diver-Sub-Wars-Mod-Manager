/* Host test of the whole core: scan -> enable -> apply -> compare with the Python tool's output -> disable -> clean.
   test_manager <update romfs> <base romfs> <python reference overlay> <mods dir> <work dir> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../app/source/core/fsutil.h"
#include "../../app/source/core/manager.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   line %d\n", __LINE__); } while (0)

static const char *ref_root, *overlay;
static int ref_count, bad_cmp, overlay_count;

static int cmp_visit(const char *rel, void *ctx) {
    (void)ctx;
    char a[900], b[900];
    snprintf(a, sizeof a, "%s/%s", ref_root, rel);
    snprintf(b, sizeof b, "%s/%s", overlay, rel);
    uint8_t *x, *y; size_t nx, ny;
    ref_count++;
    if (fsu_read_file(a, &x, &nx) || fsu_read_file(b, &y, &ny)) { bad_cmp++; printf("   missing %s\n", rel); return 0; }
    if (nx != ny || memcmp(x, y, nx)) { bad_cmp++; printf("   differs %s (%zu vs %zu)\n", rel, nx, ny); }
    free(x); free(y);
    return 0;
}
static int count_visit(const char *rel, void *ctx) { (void)rel; (void)ctx; overlay_count++; return 0; }

static void progress(void *ctx, const char *what, int done, int total) { (void)ctx; printf("   [%d/%d] %s\n", done, total, what); }

int main(int argc, char **argv) {
    if (argc < 6) return 2;
    const char *roots[2] = { argv[1], argv[2] };
    ref_root = argv[3];
    const char *mods = argv[4];
    char work[600], state[700], ov[700];
    snprintf(work, sizeof work, "%s", argv[5]);
    snprintf(state, sizeof state, "%s/state.json", work);
    snprintf(ov, sizeof ov, "%s/overlay", work);
    overlay = ov;
    fsu_mkdirs(work);

    GameFs *g = gamefs_open_dirs(roots, 2);
    ModList l;
    mgr_scan(mods, state, &l);
    CHECK(l.n == 2, "two example mods found, got %d", l.n);
    for (int i = 0; i < l.n; i++) CHECK(l.items[i].valid, "%s valid (%s)", l.items[i].meta.id, l.items[i].problem);
    for (int i = 0; i < l.n; i++) l.items[i].enabled = 1;

    char err[200] = "";
    int written = 0;
    CHECK(mgr_apply(&l, g, ov, state, progress, NULL, err, sizeof err, &written) == 0, "apply: %s", err);
    CHECK(written == 10, "10 files written, got %d", written);
    fsu_walk_files(ref_root, "", cmp_visit, NULL);
    CHECK(ref_count == 10 && bad_cmp == 0, "C overlay equals the Python overlay (%d compared, %d bad)", ref_count, bad_cmp);

    /* state round trip: a fresh scan sees both enabled and remembers the files */
    mgr_free(&l);
    mgr_scan(mods, state, &l);
    CHECK(l.n == 2 && l.items[0].enabled && l.items[1].enabled, "state restores enabled flags");
    CHECK(g_state_nfiles == 10, "state remembers 10 files, got %d", g_state_nfiles);

    /* disable the stats mod: its file disappears, the text files stay */
    for (int i = 0; i < l.n; i++) if (!strcmp(l.items[i].meta.id, "turbo-garfish")) l.items[i].enabled = 0;
    CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &written) == 0 && written == 9, "reapply without turbo: %d files", written);
    char p[900];
    snprintf(p, sizeof p, "%s/bxml/pscope_ply01_stats.bxml", ov);
    CHECK(!fsu_exists(p), "stats file removed");
    CHECK(!fsu_is_dir((snprintf(p, sizeof p, "%s/bxml", ov), p)), "empty bxml folder removed");

    /* disable everything: overlay is empty */
    for (int i = 0; i < l.n; i++) l.items[i].enabled = 0;
    CHECK(mgr_apply(&l, g, ov, state, NULL, NULL, err, sizeof err, &written) == 0 && written == 0, "apply with nothing enabled");
    overlay_count = 0;
    fsu_walk_files(ov, "", count_visit, NULL);
    CHECK(overlay_count == 0, "overlay has no files left (%d)", overlay_count);

    /* a broken mod is reported by validation against the game files */
    char badmod[700];
    snprintf(badmod, sizeof badmod, "%s/badmod", work);
    const char *mj = "{\"schema\":1,\"id\":\"bad-mod\",\"name\":\"b\",\"version\":\"1.0.0\",\"author\":\"a\",\"description\":\"d\"}";
    snprintf(p, sizeof p, "%s/mod.json", badmod);
    fsu_write_file(p, (const uint8_t *)mj, strlen(mj));
    snprintf(p, sizeof p, "%s/patches/p.json", badmod);
    const char *pj = "{\"file\":\"text/US_English.bxml\",\"ops\":[{\"match\":{\"tag\":\"string\",\"key\":\"nope\"},\"set\":{\"text\":\"x\"}}]}";
    fsu_write_file(p, (const uint8_t *)pj, strlen(pj));
    ModSrc *s = modsrc_open(badmod);
    CHECK(s && mgr_validate(s, NULL, err, sizeof err) == 0, "structurally fine without the game files");
    CHECK(mgr_validate(s, g, err, sizeof err) != 0 && strstr(err, "nothing matches"), "dry run catches the bad patch: %s", err);
    modsrc_close(s);

    mgr_free(&l);
    gamefs_close(g);
    printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails ? 1 : 0;
}
