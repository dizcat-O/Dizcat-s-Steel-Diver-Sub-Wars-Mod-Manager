#include "manager.h"
#include "fsutil.h"
#include "lmxb.h"
#include "mjson.h"
#include "patch.h"
#include "amx.h"
#include "emblem.h"
#include "sha256.h"
#include "urlcheck.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char **g_state_files, **g_state_owners;
int g_state_nfiles;

static void seterr(char *err, size_t n, const char *fmt, const char *a) { if (err && n) snprintf(err, n, fmt, a); }
static int safe_name(const char *n);
static int is_hex64(const char *s) { if (strlen(s) != 64) return 0; for (; *s; s++) if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'))) return 0; return 1; }

static char g_dl_dir[300] = "downloads";
void mgr_set_download_dir(const char *dir) { snprintf(g_dl_dir, sizeof g_dl_dir, "%s", dir); }
void mgr_remote_cache_path(const ModMeta *m, int o, int c, char *out, size_t n) {
    snprintf(out, n, "%s/%s_%s_%s_%.12s.bin", g_dl_dir, m->id, m->opt[o].id, m->opt[o].ch[c].id, m->opt[o].ch[c].rsha);
}
int mgr_remote_cached(const ModMeta *m, int o, int c) {
    char p[500];
    uint8_t *b; size_t len;
    mgr_remote_cache_path(m, o, c, p, sizeof p);
    if (fsu_read_file(p, &b, &len) != 0) return 0;
    free(b);
    return len == m->opt[o].ch[c].rsize;
}

/* ------------------------------------------------------------------ metadata + validation */

static JVal *read_json(ModSrc *s, const char *name, char *err, size_t errsz) {
    uint8_t *b; size_t n;
    if (s->read(s->ctx, name, &b, &n) != 0) { seterr(err, errsz, "%s missing", name); return NULL; }
    char perr[96];
    JVal *v = json_parse((const char *)b, n, perr, sizeof perr);
    free(b);
    if (!v) { if (err && errsz) snprintf(err, errsz, "%s: %s", name, perr); return NULL; }
    return v;
}

static int id_ok(const char *id) {
    size_t n = strlen(id);
    if (n < 2 || n > 48) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c == '-' && i > 0);
        if (!ok) return 0;
    }
    return 1;
}

static int version_ok(const char *v) {
    int dots = 0, digits = 0;
    for (; *v; v++) {
        if (*v == '.') { if (!digits) return 0; dots++; digits = 0; }
        else if (isdigit((unsigned char)*v)) digits++;
        else return 0;
    }
    return dots == 2 && digits > 0;
}

static void copy_field(char *dst, size_t n, const JVal *obj, const char *key) {
    snprintf(dst, n, "%s", json_str(json_get(obj, key), ""));
}

static char g_title[17] = TITLE_ID;
void mgr_set_title(const char *hex16) { if (hex16 && strlen(hex16) == 16) { memcpy(g_title, hex16, 16); g_title[16] = 0; } }
const char *mgr_title(void) { return g_title; }

int mgr_read_meta(ModSrc *s, ModMeta *m, char *err, size_t errsz) {
    JVal *j = read_json(s, "mod.json", err, errsz);
    if (!j) return -1;
    int rc = -1;
    const JVal *schema = json_get(j, "schema");
    if (!schema || schema->t != J_NUM || (int)schema->num != 1) { seterr(err, errsz, "%s", "mod.json: schema must be 1"); goto out; }
    memset(m, 0, sizeof *m);
    const JVal *ic = json_get(j, "icon");
    m->icon = (ic && ic->t == J_NUM && ic->num >= 0 && ic->num < 36) ? (int)ic->num : -1;
    copy_field(m->id, sizeof m->id, j, "id");
    copy_field(m->name, sizeof m->name, j, "name");
    copy_field(m->version, sizeof m->version, j, "version");
    copy_field(m->author, sizeof m->author, j, "author");
    copy_field(m->desc, sizeof m->desc, j, "description");
    const char *req[] = { m->id, m->name, m->version, m->author, m->desc };
    static const char *names[] = { "id", "name", "version", "author", "description" };
    for (int i = 0; i < 5; i++) if (!req[i][0]) { seterr(err, errsz, "mod.json: '%s' is required", names[i]); goto out; }
    if (!id_ok(m->id)) { seterr(err, errsz, "%s", "mod.json: id must be lowercase letters, digits and '-'"); goto out; }
    if (!version_ok(m->version)) { seterr(err, errsz, "%s", "mod.json: version must look like 1.2.3"); goto out; }
    const JVal *game = json_get(j, "game"), *tids = json_get(game, "title_ids");
    if (tids && tids->t == J_ARR) {
        int found = 0;
        for (size_t i = 0; i < tids->n; i++) if (!strcmp(json_str(tids->items[i], ""), TITLE_ID) || !strcmp(json_str(tids->items[i], ""), g_title)) found = 1;
        if (!found) { seterr(err, errsz, "mod.json: game.title_ids must include %s", TITLE_ID); goto out; }
    }
    const JVal *opts = json_get(j, "options");
    if (opts && opts->t == J_ARR) {
        if (opts->n > MOD_MAX_OPT) { seterr(err, errsz, "%s", "mod.json: at most 3 options"); goto out; }
        for (size_t o = 0; o < opts->n; o++) {
            ModOption *po = &m->opt[m->nopt];
            const JVal *jo = opts->items[o], *chs = json_get(jo, "choices");
            copy_field(po->id, sizeof po->id, jo, "id");
            copy_field(po->name, sizeof po->name, jo, "name");
            po->on_hull = json_bool(json_get(jo, "hull"), 1);
            if (!id_ok(po->id) || !po->name[0] || !chs || chs->t != J_ARR || chs->n == 0 || chs->n > MOD_MAX_CH) { seterr(err, errsz, "%s", "mod.json: bad option (id, name, 1 to 48 choices)"); goto out; }
            const JVal *em = json_get(jo, "emblem");
            if (em && em->t == J_OBJ) {
                copy_field(po->em_left, sizeof po->em_left, em, "left");
                copy_field(po->em_right, sizeof po->em_right, em, "right");
                copy_field(po->em_tpl, sizeof po->em_tpl, em, "template");
                if (!po->em_left[0] || !po->em_right[0] || !po->em_tpl[0] || !safe_name(po->em_left) || !safe_name(po->em_right) || !safe_name(po->em_tpl)) {
                    seterr(err, errsz, "%s", "mod.json: an emblem block needs safe 'left', 'right' and 'template' paths"); goto out;
                }
            }
            for (size_t c = 0; c < chs->n; c++) {
                ModChoice *pc = &po->ch[po->nch];
                copy_field(pc->id, sizeof pc->id, chs->items[c], "id");
                copy_field(pc->name, sizeof pc->name, chs->items[c], "name");
                if (!id_ok(pc->id) || !pc->name[0]) { seterr(err, errsz, "%s", "mod.json: bad choice (id, name)"); goto out; }
                pc->empty = json_bool(json_get(chs->items[c], "empty"), 0);
                copy_field(pc->game, sizeof pc->game, chs->items[c], "game");
                if (pc->game[0] && (!po->em_left[0] || !safe_name(pc->game))) { seterr(err, errsz, "%s", "mod.json: a 'game' choice needs a safe path and the option's emblem block"); goto out; }
                const JVal *rm = json_get(chs->items[c], "remote");
                if (rm && rm->t == J_OBJ) {
                    const JVal *rz = json_get(rm, "size");
                    pc->remote = 1;
                    copy_field(pc->rpath, sizeof pc->rpath, rm, "path");
                    copy_field(pc->rurl, sizeof pc->rurl, rm, "url");
                    copy_field(pc->rsha, sizeof pc->rsha, rm, "sha256");
                    pc->rsize = (rz && rz->t == J_NUM && rz->num > 0 && rz->num <= 32.0 * 1024 * 1024) ? (uint32_t)rz->num : 0;
                    if (!url_allowed(pc->rurl, 1) || !is_hex64(pc->rsha) || !pc->rsize || !pc->rpath[0] || !safe_name(pc->rpath)) {
                        seterr(err, errsz, "%s", "mod.json: a remote choice needs an https url, a sha256, a size and a safe path"); goto out;
                    }
                }
                po->nch++;
            }
            m->nopt++;
        }
    }
    rc = 0;
out:
    json_free(j);
    return rc;
}

static int safe_name(const char *n) {
    if (!n[0] || n[0] == '/' || n[0] == '\\' || strchr(n, ':')) return 0;
    for (const char *p = n; *p; p++) {
        if (*p == '.' && p[1] == '.' && (p == n || p[-1] == '/') && (p[2] == '/' || p[2] == 0)) return 0;
    }
    return 1;
}

/* apply one patch description to the game's files; if out_root is NULL nothing is written (dry run) */
typedef struct { char **paths; char **owners; int n, cap; } FileSet;

static void fs_free(FileSet *f) {
    for (int i = 0; i < f->n; i++) { free(f->paths[i]); free(f->owners[i]); }
    free(f->paths); free(f->owners);
    memset(f, 0, sizeof *f);
}

static int fs_find(const FileSet *f, const char *p) {
    for (int i = 0; i < f->n; i++) if (!strcmp(f->paths[i], p)) return i;
    return -1;
}

static int fs_set(FileSet *f, const char *p, const char *owner) {
    int i = fs_find(f, p);
    if (i >= 0) { free(f->owners[i]); f->owners[i] = strdup(owner); return 0; }
    if (f->n == f->cap) {
        int nc = f->cap ? f->cap * 2 : 32;
        char **np = (char **)realloc(f->paths, (size_t)nc * sizeof(char *));
        char **no = (char **)realloc(f->owners, (size_t)nc * sizeof(char *));
        if (!np || !no) return -1;
        f->paths = np; f->owners = no; f->cap = nc;
    }
    f->paths[f->n] = strdup(p);
    f->owners[f->n] = strdup(owner);
    f->n++;
    return 0;
}

static int run_patch(const JVal *patch, GameFs *g, const char *out_root, FileSet *written, const char *owner, char *err, size_t errsz) {
    const char *pattern = json_str(json_get(patch, "file"), "");
    const JVal *ops = json_get(patch, "ops");
    if (!pattern[0] || !safe_name(pattern) || !ops || ops->t != J_ARR || ops->n == 0) { seterr(err, errsz, "%s", "a patch needs 'file' and a non-empty 'ops'"); return -1; }
    char **rels = NULL; int n = 0;
    if (!g) { seterr(err, errsz, "%s", "the game's files are not available (is Steel Diver installed on the SD card?)"); return -1; }
    if (g->glob(g->ctx, pattern, &rels, &n) != 0 || n == 0) { names_free(rels, 0); seterr(err, errsz, "game file not found: %s (is the folder missing from 3ds/SDSWModManager/game on the SD?)", pattern); return -1; }
    int rc = 0, touched = 0;
    int is_amx = !strcmp(json_str(json_get(patch, "kind"), ""), "amx");
    for (int i = 0; i < n && rc == 0; i++) {
        uint8_t *src = NULL; size_t sl = 0;
        char out_path[700];
        out_path[0] = 0;
        int stacked = 0;
        if (out_root) {
            snprintf(out_path, sizeof out_path, "%s/%s", out_root, rels[i]);
            if (fs_find(written, rels[i]) >= 0 && fsu_read_file(out_path, &src, &sl) == 0) stacked = 1;   /* earlier patch of this run */
        }
        if (!stacked && g->read(g->ctx, rels[i], &src, &sl) != 0) { seterr(err, errsz, "cannot read game file %s", rels[i]); rc = -1; break; }
        char perr[96];
        if (is_amx) {                                              /* script patch: text constants of the data section */
            uint8_t *ob = NULL; size_t ol = 0;
            int ch = amx_apply_ops(src, sl, ops, &ob, &ol, perr, sizeof perr);
            free(src);
            if (ch < 0) { snprintf(err, errsz, "%s: %s", rels[i], perr); rc = -1; break; }
            if (ch == 0) continue;
            touched++;
            if (out_root) {
                if (fsu_write_file(out_path, ob, ol) != 0) { seterr(err, errsz, "cannot write %s", rels[i]); rc = -1; }
                else fs_set(written, rels[i], owner);
            }
            free(ob);
            continue;
        }
        LxDoc *d = lx_parse(src, sl, perr, sizeof perr);
        free(src);
        if (!d) { snprintf(err, errsz, "%s: %s", rels[i], perr); rc = -1; break; }
        if (patch_apply_ops(d, ops, perr, sizeof perr) != 0) { snprintf(err, errsz, "%s: %s", rels[i], perr); lx_free(d); rc = -1; break; }
        if (out_root) {
            size_t ol;
            uint8_t *ob = lx_serialize(d, &ol);
            if (!ob || fsu_write_file(out_path, ob, ol) != 0) { seterr(err, errsz, "cannot write %s", rels[i]); rc = -1; }
            else fs_set(written, rels[i], owner);
            free(ob);
        }
        lx_free(d);
    }
    names_free(rels, n);
    if (rc == 0 && is_amx && touched == 0) { seterr(err, errsz, "%s", "the script patch changes nothing (another mod may already have changed those scripts)"); rc = -1; }
    return rc;
}

static int ends_with(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcmp(s + a - b, suf);
}

int mgr_validate(ModSrc *s, GameFs *g, char *err, size_t errsz) {
    ModMeta *mp = (ModMeta *)malloc(sizeof *mp);                 /* 19 KB: the console's stack is small, keep it off it */
    if (!mp) { seterr(err, errsz, "%s", "out of memory"); return -1; }
    if (mgr_read_meta(s, mp, err, errsz) != 0) { free(mp); return -1; }
    char **romfs, **patches;
    int nr, np;
    s->list(s->ctx, "romfs/", &romfs, &nr);
    s->list(s->ctx, "patches/", &patches, &np);
    int npj = 0, rc = 0;
    for (int i = 0; i < nr; i++) if (!safe_name(romfs[i])) { seterr(err, errsz, "unsafe path in mod: %s", romfs[i]); rc = -1; }
    for (int i = 0; i < np && rc == 0; i++) {
        if (!ends_with(patches[i], ".json")) continue;
        npj++;
        JVal *p = read_json(s, patches[i], err, errsz);
        if (!p) { rc = -1; break; }
        if (g) {
            char perr[160];
            FileSet none = { 0 };
            if (run_patch(p, g, NULL, &none, mp->id, perr, sizeof perr) != 0) { if (err && errsz) snprintf(err, errsz, "%s: %s", patches[i], perr); rc = -1; }
        } else {
            const JVal *ops = json_get(p, "ops");
            if (!json_get(p, "file") || !ops || ops->t != J_ARR || !ops->n) { seterr(err, errsz, "%s: needs 'file' and a non-empty 'ops'", patches[i]); rc = -1; }
        }
        json_free(p);
    }
    for (int o = 0; o < mp->nopt && rc == 0; o++)             /* every choice of every option must bring files */
        for (int c = 0; c < mp->opt[o].nch && rc == 0; c++) {
            char prefix[200], **names; int n;
            snprintf(prefix, sizeof prefix, "options/%s/%s/romfs/", mp->opt[o].id, mp->opt[o].ch[c].id);
            s->list(s->ctx, prefix, &names, &n);
            for (int i = 0; i < n; i++) if (!safe_name(names[i])) { seterr(err, errsz, "unsafe path in mod: %s", names[i]); rc = -1; }
            const ModChoice *pc = &mp->opt[o].ch[c];
            if (rc == 0 && n == 0 && !pc->remote && !pc->empty && !pc->game[0]) { if (err && errsz) snprintf(err, errsz, "option %s / %s has no files", mp->opt[o].id, pc->id); rc = -1; }
            if (rc == 0 && pc->game[0] && g) {                    /* the game's emblem must be readable */
                uint8_t *px = (uint8_t *)malloc(EMBLEM_W * EMBLEM_H * 4);
                char e2[120];
                if (!px || emblem_rgba_from_game(g, pc->game, px, e2, sizeof e2) != 0) { if (err && errsz) snprintf(err, errsz, "option %s / %s: %s", mp->opt[o].id, pc->id, px ? e2 : "out of memory"); rc = -1; }
                free(px);
            }
            names_free(names, n);
        }
    if (rc == 0 && nr == 0 && npj == 0 && mp->nopt == 0) { seterr(err, errsz, "%s", "a mod needs romfs/ files, patches/*.json or options"); rc = -1; }
    names_free(romfs, nr);
    names_free(patches, np);
    free(mp);
    return rc;
}

/* ------------------------------------------------------------------ build one mod */

static int copy_tree(ModSrc *s, const char *prefix, const char *owner, const char *out_root, FileSet *written, char *err, size_t errsz) {
    char **names; int n, rc = 0;
    s->list(s->ctx, prefix, &names, &n);
    size_t pl = strlen(prefix);
    for (int i = 0; i < n && rc == 0; i++) {
        if (!safe_name(names[i])) { seterr(err, errsz, "unsafe path: %s", names[i]); rc = -1; break; }
        const char *rel = names[i] + pl;
        if (!rel[0]) continue;
        uint8_t *b; size_t len;
        char p[700];
        snprintf(p, sizeof p, "%s/%s", out_root, rel);
        if (s->read(s->ctx, names[i], &b, &len) != 0 || fsu_write_file(p, b, len) != 0) { seterr(err, errsz, "cannot write %s", rel); rc = -1; }
        else { fs_set(written, rel, owner); }
        if (rc == 0) free(b);
    }
    names_free(names, n);
    return rc;
}

static int build_mod(ModSrc *s, const ModItem *it, GameFs *g, const char *out_root, FileSet *written, char *err, size_t errsz) {
    const ModMeta *m = &it->meta;
    char **romfs, **patches;
    int nr, np, rc = 0;
    for (int o = 0; o < m->nopt && rc == 0; o++) {          /* the files of the chosen choice of every option */
        int k = it->sel[o] >= 0 && it->sel[o] < m->opt[o].nch ? it->sel[o] : 0;
        const ModChoice *ch = &m->opt[o].ch[k];
        if (ch->remote) {                                            /* downloaded earlier from the chooser, checked again here */
            char cp[500], dst[700];
            uint8_t *b; size_t len;
            mgr_remote_cache_path(m, o, k, cp, sizeof cp);
            if (fsu_read_file(cp, &b, &len) != 0) {
                if (err && errsz) snprintf(err, errsz, "%s: '%s' is not downloaded yet. Open the mod with Y and choose it.", m->name, ch->name);
                rc = -1;
            } else {
                char hex[65];
                sha256_hex(b, len, hex);
                if (len != ch->rsize || strcmp(hex, ch->rsha) != 0) {
                    fsu_remove(cp);
                    if (err && errsz) snprintf(err, errsz, "%s: the download of '%s' was damaged. Open the mod with Y and choose it again.", m->name, ch->name);
                    rc = -1;
                } else {
                    snprintf(dst, sizeof dst, "%s/%s", out_root, ch->rpath);
                    if (fsu_write_file(dst, b, len) != 0) { seterr(err, errsz, "cannot write %s", ch->rpath); rc = -1; }
                    else fs_set(written, ch->rpath, m->id);
                }
                free(b);
            }
            continue;
        }
        if (ch->empty) continue;
        if (ch->game[0]) {                                           /* one of the game's own emblems, cut in two for the hull */
            const ModOption *po = &m->opt[o];
            uint8_t *px = (uint8_t *)malloc(EMBLEM_W * EMBLEM_H * 4), *lb = NULL, *rb = NULL;
            size_t ll = 0, rl = 0;
            char e2[160], dst[700];
            if (!px) { seterr(err, errsz, "%s", "out of memory"); rc = -1; break; }
            if (emblem_rgba_from_game(g, ch->game, px, e2, sizeof e2) != 0 || emblem_build_halves(g, po->em_tpl, px, &lb, &ll, &rb, &rl, e2, sizeof e2) != 0) {
                if (err && errsz) snprintf(err, errsz, "%s: %s", m->name, e2);
                rc = -1;
            } else {
                snprintf(dst, sizeof dst, "%s/%s", out_root, po->em_left);
                if (fsu_write_file(dst, lb, ll) != 0) { seterr(err, errsz, "cannot write %s", po->em_left); rc = -1; }
                else fs_set(written, po->em_left, m->id);
                snprintf(dst, sizeof dst, "%s/%s", out_root, po->em_right);
                if (rc == 0 && fsu_write_file(dst, rb, rl) != 0) { seterr(err, errsz, "cannot write %s", po->em_right); rc = -1; }
                else if (rc == 0) fs_set(written, po->em_right, m->id);
            }
            free(px); free(lb); free(rb);
            continue;
        }
        char prefix[200];
        snprintf(prefix, sizeof prefix, "options/%s/%s/romfs/", m->opt[o].id, ch->id);
        rc = copy_tree(s, prefix, m->id, out_root, written, err, errsz);
    }
    s->list(s->ctx, "romfs/", &romfs, &nr);
    s->list(s->ctx, "patches/", &patches, &np);
    for (int i = 0; i < nr && rc == 0; i++) {
        if (!safe_name(romfs[i])) { seterr(err, errsz, "unsafe path: %s", romfs[i]); rc = -1; break; }
        uint8_t *b; size_t n;
        const char *rel = romfs[i] + 6;
        if (!rel[0]) continue;
        char p[700];
        snprintf(p, sizeof p, "%s/%s", out_root, rel);
        if (s->read(s->ctx, romfs[i], &b, &n) != 0 || fsu_write_file(p, b, n) != 0) { seterr(err, errsz, "cannot write %s", rel); rc = -1; }
        else fs_set(written, rel, m->id);
        if (rc == 0) free(b);
    }
    for (int i = 0; i < np && rc == 0; i++) {
        if (!ends_with(patches[i], ".json")) continue;
        JVal *p = read_json(s, patches[i], err, errsz);
        if (!p) { rc = -1; break; }
        char perr[160];
        if (run_patch(p, g, out_root, written, m->id, perr, sizeof perr) != 0) { if (err && errsz) snprintf(err, errsz, "%s %s: %s", m->id, patches[i], perr); rc = -1; }
        json_free(p);
    }
    names_free(romfs, nr);
    names_free(patches, np);
    return rc;
}

/* ------------------------------------------------------------------ state */

static void state_clear(void) {
    for (int i = 0; i < g_state_nfiles; i++) { free(g_state_files[i]); free(g_state_owners[i]); }
    free(g_state_files); free(g_state_owners);
    g_state_files = g_state_owners = NULL;
    g_state_nfiles = 0;
}

int mgr_save_state(const char *state_path, const ModList *l, const char *const *files, const char *const *owners, int nfiles) {
    SBuf b;
    sb_init(&b);
    sb_addf(&b, "{\n \"schema\": 1,\n \"mods\": [");
    for (int i = 0; i < l->n; i++) {
        sb_addf(&b, "%s\n  {\"id\": ", i ? "," : "");
        sb_add_json_str(&b, l->items[i].meta.id);
        sb_addf(&b, ", \"enabled\": %s", l->items[i].enabled ? "true" : "false");
        if (l->items[i].meta.nopt) {
            sb_addf(&b, ", \"opts\": {");
            for (int o = 0; o < l->items[i].meta.nopt; o++) {
                const ModOption *po = &l->items[i].meta.opt[o];
                int k = l->items[i].sel[o] >= 0 && l->items[i].sel[o] < po->nch ? l->items[i].sel[o] : 0;
                if (o) sb_addf(&b, ", ");
                sb_add_json_str(&b, po->id);
                sb_addf(&b, ": ");
                sb_add_json_str(&b, po->ch[k].id);
            }
            sb_addf(&b, "}");
        }
        sb_addf(&b, "}");
    }
    sb_addf(&b, "\n ],\n \"files\": {");
    for (int i = 0; i < nfiles; i++) {
        sb_addf(&b, "%s\n  ", i ? "," : "");
        sb_add_json_str(&b, files[i]);
        sb_add(&b, ": ", 2);
        sb_add_json_str(&b, owners[i]);
    }
    sb_addf(&b, "\n }\n}\n");
    int rc = fsu_write_file(state_path, (const uint8_t *)b.d, b.n);
    sb_free(&b);
    return rc;
}

/* ------------------------------------------------------------------ scan */

typedef struct { char dir[300]; char **names; int *isdir; int n, cap; } ScanCtx;

static int scan_cb(const char *name, int is_dir, void *vctx) {
    ScanCtx *c = (ScanCtx *)vctx;
    if (!is_dir && !ends_with(name, ".sdmod")) return 0;
    if (c->n == c->cap) {
        int nc = c->cap ? c->cap * 2 : 16;
        c->names = (char **)realloc(c->names, (size_t)nc * sizeof(char *));
        c->isdir = (int *)realloc(c->isdir, (size_t)nc * sizeof(int));
        c->cap = nc;
    }
    c->names[c->n] = strdup(name);
    c->isdir[c->n++] = is_dir;
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int list_push(ModList *l, const ModItem *it) {
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 16;
        ModItem *ni = (ModItem *)realloc(l->items, (size_t)nc * sizeof(ModItem));
        if (!ni) return -1;
        l->items = ni; l->cap = nc;
    }
    l->items[l->n++] = *it;
    return 0;
}

void mgr_free(ModList *l) { free(l->items); memset(l, 0, sizeof *l); }

int mgr_scan(const char *mods_dir, const char *state_path, ModList *out) {
    memset(out, 0, sizeof *out);
    ScanCtx c = { "", NULL, NULL, 0, 0 };
    snprintf(c.dir, sizeof c.dir, "%s", mods_dir);
    fsu_list(mods_dir, scan_cb, &c);
    if (c.n) qsort(c.names, (size_t)c.n, sizeof(char *), cmp_str);

    /* state: order + enabled flags + last written files */
    state_clear();
    JVal *st = NULL;
    uint8_t *sb; size_t sl;
    if (fsu_read_file(state_path, &sb, &sl) == 0) { st = json_parse((const char *)sb, sl, NULL, 0); free(sb); }
    const JVal *smods = json_get(st, "mods");
    const JVal *sfiles = json_get(st, "files");
    if (sfiles && sfiles->t == J_OBJ) {
        g_state_files = (char **)calloc(sfiles->n + 1, sizeof(char *));
        g_state_owners = (char **)calloc(sfiles->n + 1, sizeof(char *));
        for (size_t i = 0; i < sfiles->n; i++) {
            g_state_files[i] = strdup(sfiles->keys[i]);
            g_state_owners[i] = strdup(json_str(sfiles->items[i], ""));
        }
        g_state_nfiles = (int)sfiles->n;
    }

    ModItem *found = (ModItem *)calloc((size_t)c.n + 1, sizeof(ModItem));
    for (int i = 0; i < c.n; i++) {
        ModItem *it = &found[i];
        snprintf(it->path, sizeof it->path, "%s/%s", mods_dir, c.names[i]);
        ModSrc *s = modsrc_open(it->path);
        if (!s) { snprintf(it->problem, sizeof it->problem, "cannot open"); snprintf(it->meta.name, sizeof it->meta.name, "%s", c.names[i]); snprintf(it->meta.id, sizeof it->meta.id, "?%s", c.names[i]); continue; }
        char err[120];
        if (mgr_read_meta(s, &it->meta, err, sizeof err) != 0) {
            snprintf(it->problem, sizeof it->problem, "%s", err);
            snprintf(it->meta.name, sizeof it->meta.name, "%s", c.names[i]);
            snprintf(it->meta.id, sizeof it->meta.id, "?%s", c.names[i]);
        } else if (mgr_validate(s, NULL, err, sizeof err) != 0) {
            snprintf(it->problem, sizeof it->problem, "%s", err);
        } else {
            it->valid = 1;
            char **n1; int c1, c2;
            s->list(s->ctx, "romfs/", &n1, &c1); names_free(n1, c1);
            s->list(s->ctx, "patches/", &n1, &c2); names_free(n1, c2);
            it->n_files = c1; it->n_patches = c2;
        }
        modsrc_close(s);
    }

    /* order: state order first, then the rest alphabetically */
    char *used = (char *)calloc((size_t)c.n + 1, 1);
    if (smods && smods->t == J_ARR) {
        for (size_t k = 0; k < smods->n; k++) {
            const char *id = json_str(json_get(smods->items[k], "id"), "");
            for (int i = 0; i < c.n; i++) {
                if (!used[i] && !strcmp(found[i].meta.id, id)) {
                    found[i].enabled = json_bool(json_get(smods->items[k], "enabled"), 0) && found[i].valid;
                    const JVal *so = json_get(smods->items[k], "opts");
                    for (int o = 0; so && o < found[i].meta.nopt; o++) {
                        const char *want = json_str(json_get(so, found[i].meta.opt[o].id), "");
                        for (int c = 0; c < found[i].meta.opt[o].nch; c++) if (!strcmp(found[i].meta.opt[o].ch[c].id, want)) found[i].sel[o] = c;
                    }
                    list_push(out, &found[i]);
                    used[i] = 1;
                    break;
                }
            }
        }
    }
    for (int i = 0; i < c.n; i++) if (!used[i]) list_push(out, &found[i]);
    free(used); free(found);
    for (int i = 0; i < c.n; i++) free(c.names[i]);
    free(c.names); free(c.isdir);
    json_free(st);
    return 0;
}

/* ------------------------------------------------------------------ apply */

static void remove_empty_parents(const char *root, const char *rel) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    for (;;) {
        char *slash = strrchr(p, '/');
        if (!slash || strlen(p) <= strlen(root)) break;
        *slash = 0;
        if (strlen(p) <= strlen(root)) break;
        if (fsu_rmdir_empty(p) != 0) break;
    }
}

int mgr_apply(const ModList *l, GameFs *g, const char *overlay_root, const char *state_path, MgrProgress cb, void *ctx,
              char *err, size_t errsz, int *files_written) {
    /* 1. take back what the previous run wrote */
    for (int i = 0; i < g_state_nfiles; i++) {
        char p[700];
        snprintf(p, sizeof p, "%s/%s", overlay_root, g_state_files[i]);
        fsu_remove(p);
        remove_empty_parents(overlay_root, g_state_files[i]);
    }
    /* 2. build every enabled mod in order */
    FileSet written = { 0 };
    int total = 0, done = 0, rc = 0;
    for (int i = 0; i < l->n; i++) if (l->items[i].enabled) total++;
    for (int i = 0; i < l->n && rc == 0; i++) {
        const ModItem *it = &l->items[i];
        if (!it->enabled) continue;
        if (cb) cb(ctx, it->meta.name, done, total);
        ModSrc *s = modsrc_open(it->path);
        if (!s) { seterr(err, errsz, "cannot open %s", it->path); rc = -1; break; }
        rc = build_mod(s, it, g, overlay_root, &written, err, errsz);
        modsrc_close(s);
        done++;
    }
    if (cb) cb(ctx, "done", done, total);
    if (rc != 0) {                                    /* leave nothing half applied */
        for (int i = 0; i < written.n; i++) {
            char p[700];
            snprintf(p, sizeof p, "%s/%s", overlay_root, written.paths[i]);
            fsu_remove(p);
            remove_empty_parents(overlay_root, written.paths[i]);
        }
        fs_free(&written);
        state_clear();
        mgr_save_state(state_path, l, NULL, NULL, 0);
        return -1;
    }
    /* 3. remember what we wrote */
    mgr_save_state(state_path, l, (const char *const *)written.paths, (const char *const *)written.owners, written.n);
    state_clear();
    g_state_files = written.paths; g_state_owners = written.owners; g_state_nfiles = written.n;
    if (files_written) *files_written = written.n;
    return 0;
}
