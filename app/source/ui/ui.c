/* The application: tabs (Mods / Store / Tools), modals and the actions behind them. */
#include <3ds.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "gfx.h"
#include "../core/fsutil.h"
#include "../core/manager.h"
#include "../core/mjson.h"
#include "../core/store.h"
#include "../core/updater.h"
#include "../core/sha256.h"
#include "../core/urlcheck.h"
#include "../core/emblem.h"
#include "../device/cia.h"
#include "../device/net.h"

#define BASE      "sdmc:/3ds/SDSWModManager"
#define MODS_DIR  BASE "/mods"
#define STATE     BASE "/state.json"
static char g_overlay[96] = "sdmc:/luma/titles/" TITLE_ID "/romfs";      /* the folder of the installed game (its region), set at start */
#define OVERLAY   g_overlay

#define TAB_H     32
#define ROW_H     46
#define LIST_Y    (TAB_H + 4)

enum { TAB_MODS = 0, TAB_STORE, TAB_TOOLS, NTABS };
static const char *const TAB_NAMES[NTABS] = { "Mods", "Store", "Tools" };
enum { T_APPLY = 0, T_ALLOFF, T_REFRESH, T_UPDATE, T_LOCAL, T_PERSONAL, T_RESET, T_ABOUT, NTOOLS };
static const char *const TOOL_NAMES[NTOOLS] = { "Apply mods now", "Turn all mods off", "Refresh the store", "Check for app updates", "Add a local store (PC)", "Add my personal store", "Reset the overlay folder", "Game files and about" };
static const char *const TOOL_HINTS[NTOOLS] = {
    "Rebuild the Luma romfs overlay from the enabled mods. Needed after every change (START does the same).",
    "Disable every mod and remove their files from the overlay: the game is back to normal.",
    "Download the community store list again.",
    "Look for a newer version of this app and install it. The app also checks by itself when it starts.",
    "Add a store served by a PC on your Wi-Fi (tools/serve_local_store.py): type the PC's address, e.g. 192.168.1.20. Type clear to remove them.",
    "One tap: adds the personal store (the music mod with its songs). Songs are downloaded here, on the console, when you pick them.",
    "Delete EVERYTHING in the game's Luma romfs folder (luma/titles/<game>/romfs), also files that were not put there by this app.",
    "Dizcat's SDSW Mod Manager v" APP_VERSION ", GPL-3.0. Mods are applied with Luma3DS LayeredFS to the romfs of Steel Diver: Sub Wars.",
};

/* ------------------------------------------------------------------ state */

static ModList g_mods;
static GxPreview g_mod_prev[64], g_store_prev[64];
static StoreList g_store;
static int g_store_state;                 /* 0 not loaded, 1 loaded, 2 failed */
static char g_store_err[160];
static GameFs *g_game;
static int g_dirty;
static int g_tab;
static int g_sel[NTABS];
static float g_scroll[NTABS], g_scroll_t[NTABS], g_selpos[NTABS], g_tabx;
static float g_vel;
static int g_quit;
static int g_tab_prev = -1, g_tab_dir = 1, g_detail_key = -1;
static float g_tab_t = 1.0f, g_enter_t[NTABS];
static float g_knob[256], g_press, g_detail_t, g_celebrate;

enum { M_NONE = 0, M_CONFIRM, M_PROGRESS, M_MESSAGE, M_OPTIONS };
static struct {
    int kind; float t; int closing;
    char title[64], msg[400];
    int act, arg;
    float frac;
    char detail[96];
    int sub;
} M;

static struct { char text[120]; u32 color; float t, in; } toast;
static struct { int down, drag, sx, sy, ly; } tc;

enum { A_NONE = 0, A_REMOVE_MOD, A_RESET_OVERLAY, A_QUIT, A_UPDATE };
static AppUpdate g_upd;

/* blocking work (network, applying) must not run inside a frame: input only records what to do afterwards */
enum { PA_NONE = 0, PA_PRIMARY, PA_APPLY, PA_FETCH, PA_CONFIRMED, PA_UPDCHECK, PA_UPDCHECK_QUIET, PA_OPT_DL, PA_LOCAL, PA_PERSONAL };
static int pa, pa_act, pa_arg;
static void pend(int k, int a, int b) { pa = k; pa_act = a; pa_arg = b; }

/* ------------------------------------------------------------------ helpers */

static void say(u32 color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast.text, sizeof toast.text, fmt, ap);
    va_end(ap);
    toast.color = color; toast.t = 3.6f; toast.in = 0;
}

static void open_message(const char *title, const char *text) {
    snprintf(M.title, sizeof M.title, "%s", title);
    snprintf(M.msg, sizeof M.msg, "%s", text);
    M.kind = M_MESSAGE; M.t = 0; M.closing = 0;
}

static int item_count(int tab) {
    if (tab == TAB_MODS) return g_mods.n;
    if (tab == TAB_STORE) return g_store.n;
    return NTOOLS;
}

static int find_mod(const char *id) {
    for (int i = 0; i < g_mods.n; i++) if (!strcmp(g_mods.items[i].meta.id, id)) return i;
    return -1;
}

static void reload_mods(void) {
    struct { char id[64]; int en, sel[MOD_MAX_OPT]; } keep[64];          /* unapplied toggles and choices survive a rescan */
    int nk = 0;
    for (int i = 0; i < g_mods.n && nk < 64; i++, nk++) {
        snprintf(keep[nk].id, sizeof keep[nk].id, "%s", g_mods.items[i].meta.id);
        keep[nk].en = g_mods.items[i].enabled;
        memcpy(keep[nk].sel, g_mods.items[i].sel, sizeof keep[nk].sel);
    }
    mgr_free(&g_mods);
    mgr_scan(MODS_DIR, STATE, &g_mods);
    for (int i = 0; i < g_mods.n; i++)
        for (int k = 0; k < nk; k++)
            if (!strcmp(g_mods.items[i].meta.id, keep[k].id)) {
                g_mods.items[i].enabled = keep[k].en && g_mods.items[i].valid;
                for (int o = 0; o < g_mods.items[i].meta.nopt; o++)
                    g_mods.items[i].sel[o] = keep[k].sel[o] >= 0 && keep[k].sel[o] < g_mods.items[i].meta.opt[o].nch ? keep[k].sel[o] : 0;
                break;
            }
    for (int i = 0; i < 64; i++) gx_preview_free(&g_mod_prev[i]);
    for (int i = 0; i < g_mods.n && i < 64; i++) {
        if (!g_mods.items[i].valid) continue;
        ModSrc *s = modsrc_open(g_mods.items[i].path);
        if (!s) continue;
        uint8_t *b; size_t n;
        if (s->read(s->ctx, "preview.t3x", &b, &n) == 0) { gx_preview_load(&g_mod_prev[i], b, n); free(b); }
        modsrc_close(s);
    }
}

/* every mod gets one of the game's 36 submarine icons: the one it asks for, or one derived from its id */
static int icon_of(const char *id, int wanted) {
    if (wanted >= 0 && wanted < 36) return wanted;
    unsigned h = 2166136261u;
    for (; *id; id++) { h ^= (unsigned char)*id; h *= 16777619u; }
    return (int)(h % 36u);
}

static int wrap_text(const char *s, float scale, float maxw, char out[][96], int maxl) {
    int nl = 0;
    char line[96] = "";
    const char *p = s;
    while (*p && nl < maxl) {
        while (*p == ' ') p++;
        char word[64];
        int wl = 0;
        while (*p && *p != ' ' && wl < 63) word[wl++] = *p++;
        word[wl] = 0;
        if (!wl) break;
        char trial[200];
        snprintf(trial, sizeof trial, "%s%s%s", line, line[0] ? " " : "", word);
        if (line[0] && gx_text_w(trial, scale) > maxw) {
            snprintf(out[nl++], 96, "%.95s", line);
            snprintf(line, sizeof line, "%.95s", word);
        } else {
            snprintf(line, sizeof line, "%.95s", trial);
        }
    }
    if (line[0] && nl < maxl) snprintf(out[nl++], 96, "%.95s", line);
    return nl;
}

typedef struct { char names[64][200]; int isdir[64]; int n; } Kids;
static int kids_cb(const char *name, int is_dir, void *c) {
    Kids *k = (Kids *)c;
    if (k->n < 64) { snprintf(k->names[k->n], sizeof k->names[0], "%s", name); k->isdir[k->n++] = is_dir; }
    return 0;
}
static void rmtree(const char *path) {
    for (;;) {                                           /* more than 64 entries: repeat until empty */
        Kids *k = (Kids *)malloc(sizeof *k);
        if (!k) return;
        k->n = 0;
        fsu_list(path, kids_cb, k);
        int n = k->n;
        for (int i = 0; i < n; i++) {
            char p[800];
            snprintf(p, sizeof p, "%s/%s", path, k->names[i]);
            if (k->isdir[i]) { rmtree(p); fsu_rmdir_empty(p); } else fsu_remove(p);
        }
        free(k);
        if (n < 64) break;
    }
}

static void render(void);

/* ---- mod options: pick a choice and see it on a random submarine ---- */
static int g_opt_mod, g_opt_o, g_opt_row, g_opt_sub;
static GxPreview g_opt_thumb[MOD_MAX_CH], g_opt_hull[MOD_MAX_CH];   /* chooser picture, and how the hull shows it (grey) */
static int g_opt_cached[MOD_MAX_CH];
static float g_opt_scroll, g_opt_scroll_t;                /* remote choices already on the SD card */
static int g_dl_mod, g_dl_o, g_dl_row;                /* the remote choice being fetched after the chooser closed */

static const uint8_t HULL_ANCHOR[36][2] = {
    {126, 145}, {129, 133}, {128, 139}, {124, 145}, {124, 145}, {126, 139},
    {124, 139}, {128, 139}, {124, 145}, {124, 145}, {124, 139}, {126, 139},
    {124, 139}, {126, 139}, {124, 133}, {126, 145}, {126, 145}, {129, 139},
    {128, 145}, {128, 151}, {128, 139}, {126, 145}, {120, 128}, {122, 139},
    {133, 133}, {129, 145}, {128, 139}, {126, 145}, {128, 133}, {128, 133},
    {128, 133}, {128, 133}, {126, 122}, {128, 133}, {126, 128}, {126, 133}
};

static void opt_free(void) { for (int i = 0; i < MOD_MAX_CH; i++) { gx_preview_free(&g_opt_thumb[i]); gx_preview_free(&g_opt_hull[i]); } }

static void opt_load(int mi, int o) {
    opt_free();
    const ModItem *it = &g_mods.items[mi];
    const ModOption *po = &it->meta.opt[o];
    ModSrc *s = modsrc_open(it->path);
    uint8_t *px = (uint8_t *)malloc(EMBLEM_W * EMBLEM_H * 4);
    for (int c = 0; c < po->nch && c < MOD_MAX_CH; c++) {
        const ModChoice *pc = &po->ch[c];
        if (pc->game[0]) {                                  /* one of the game's own emblems, read from the player's game files */
            char e2[120];
            if (px && emblem_rgba_from_game(g_game, pc->game, px, e2, sizeof e2) == 0) {
                gx_pic_from_rgba(&g_opt_thumb[c], px, EMBLEM_W, EMBLEM_H);
                emblem_to_gray(px);
                gx_pic_from_rgba(&g_opt_hull[c], px, EMBLEM_W, EMBLEM_H);
            }
            continue;
        }
        if (!s) continue;
        char name[200];
        uint8_t *b; size_t n;
        snprintf(name, sizeof name, "options/%s/%s/thumb.t3x", po->id, pc->id);
        if (s->read(s->ctx, name, &b, &n) == 0) { gx_pic_load(&g_opt_thumb[c], b, n); free(b); }
        snprintf(name, sizeof name, "options/%s/%s/hull.t3x", po->id, pc->id);
        if (s->read(s->ctx, name, &b, &n) == 0) { gx_pic_load(&g_opt_hull[c], b, n); free(b); }
    }
    free(px);
    if (s) modsrc_close(s);
    for (int c = 0; c < po->nch && c < MOD_MAX_CH; c++) g_opt_cached[c] = po->ch[c].remote ? mgr_remote_cached(&it->meta, o, c) : 1;
    g_opt_o = o;
    g_opt_row = it->sel[o] >= 0 && it->sel[o] < po->nch ? it->sel[o] : 0;
    float rowy = (float)(g_opt_row / 4) * 60.0f - 60.0f;       /* the current choice in the middle row */
    int rows = (po->nch + 3) / 4;
    float mx = (float)rows * 60.0f - 174.0f;
    g_opt_scroll = g_opt_scroll_t = clampf(rowy, 0, mx > 0 ? mx : 0);
}

static void open_options(int mi) {
    const ModItem *it = &g_mods.items[mi];
    snprintf(M.title, sizeof M.title, "%s", it->meta.name);
    g_opt_mod = mi;
    g_opt_sub = (int)(svcGetSystemTick() % 36);
    opt_load(mi, 0);
    M.kind = M_OPTIONS; M.t = 0; M.closing = 0;
}

/* ------------------------------------------------------------------ actions */

static void open_confirm(const char *title, const char *msg, int act, int arg) {
    snprintf(M.title, sizeof M.title, "%s", title);
    snprintf(M.msg, sizeof M.msg, "%s", msg);
    M.kind = M_CONFIRM; M.act = act; M.arg = arg; M.t = 0; M.closing = 0;
}

static void open_progress(const char *title) {
    snprintf(M.title, sizeof M.title, "%s", title);
    M.detail[0] = 0; M.frac = 0; M.kind = M_PROGRESS; M.t = 1; M.closing = 0;
    M.sub = (int)(svcGetSystemTick() % 36);
}

static void close_progress(void) { M.kind = M_NONE; M.t = 0; }

static void apply_progress(void *ctx, const char *what, int done, int total) {
    (void)ctx;
    snprintf(M.detail, sizeof M.detail, "%s", what);
    M.frac = total ? (float)done / (float)total : 1.0f;
    render();
}

static void do_apply(void) {
    open_progress("Applying mods");
    char err[300] = "";
    int written = 0;
    fsu_mkdirs(OVERLAY);
    int rc = mgr_apply(&g_mods, g_game, OVERLAY, STATE, apply_progress, NULL, err, sizeof err, &written);
    close_progress();
    if (rc == 0) { g_dirty = 0; g_celebrate = 1.6f; say(COL_GOOD, "Applied: %d file(s) in the overlay. Start the game.", written); }
    else {
        if (!g_game) { size_t l = strlen(err); snprintf(err + l, sizeof err - l, "  %s", game_status()); }
        open_message("Could not apply the mods", err);
    }
}

static int net_cb(void *ctx, double got, double total) {
    (void)ctx;
    M.frac = total > 0 ? (float)(got / total) : 0.0f;
    snprintf(M.detail, sizeof M.detail, "%.0f KB", got / 1024.0);
    render();
    hidScanInput();
    return (hidKeysDown() & KEY_B) ? 1 : 0;
}

/* ---- local stores: a list of index urls (https, or http on a private network address) the user added, one per line */
#define SOURCES_FILE BASE "/sources.txt"

static int read_sources(char urls[4][200]) {
    uint8_t *b; size_t n;
    int cnt = 0;
    if (fsu_read_file(SOURCES_FILE, &b, &n) != 0) return 0;
    char *text = (char *)malloc(n + 1);
    if (!text) { free(b); return 0; }
    memcpy(text, b, n); text[n] = 0; free(b);
    for (char *line = strtok(text, "\r\n"); line && cnt < 4; line = strtok(NULL, "\r\n")) {
        while (*line == ' ' || *line == '\t') line++;
        if (!*line || *line == '#' || strlen(line) >= 200 || !url_allowed(line, 1)) continue;
        snprintf(urls[cnt++], 200, "%s", line);
    }
    free(text);
    return cnt;
}

static int lan_host_listed(const char *url) {                      /* a LAN address is only used if the user typed it as a store */
    char srcs[4][200], h1[64], h2[64];
    int ns = read_sources(srcs);
    if (url_host(url, h1, sizeof h1) != 0) return 0;
    for (int i = 0; i < ns; i++) if (url_host(srcs[i], h2, sizeof h2) == 0 && !strcmp(h1, h2)) return 1;
    return 0;
}

static void fetch_store(void) {
    open_progress("Contacting the store");
    uint8_t *buf; size_t len;
    char err[160] = "";
    char srcs[4][200];
    int ns = read_sources(srcs);
    store_free(&g_store);
    int main_ok = net_get(STORE_INDEX_URL, &buf, &len, 1024 * 1024, net_cb, NULL, err, sizeof err) == 0;
    if (main_ok) {
        if (store_parse((const char *)buf, len, &g_store, err, sizeof err) != 0) {
            main_ok = 0;
            if (!ns) { g_store_state = 2; snprintf(g_store_err, sizeof g_store_err, "%s", err); close_progress(); open_message("The store list is not valid", err); free(buf); return; }
        }
        free(buf);
    } else if (!ns) {
        g_store_state = 2;
        snprintf(g_store_err, sizeof g_store_err, "%s", err);
        close_progress();
        open_message("The store could not be reached", err);
        return;
    }
    for (int i = 0; i < ns; i++) {                                  /* local stores, merged after the community store */
        char e2[120] = "";
        uint8_t *sb; size_t sl;
        snprintf(M.detail, sizeof M.detail, "%s", srcs[i]);
        render();
        if (net_get(srcs[i], &sb, &sl, 1024 * 1024, net_cb, NULL, e2, sizeof e2) == 0) {
            StoreList more;
            if (store_parse_ex((const char *)sb, sl, &more, e2, sizeof e2, 1) == 0) store_append(&g_store, &more, 48);
            free(sb);
        } else {
            say(COL_BRASS, "Local store not reachable: %s", srcs[i]);
        }
    }
    g_store_state = 1;
    g_sel[TAB_STORE] = 0;
    for (int i = 0; i < 64; i++) gx_preview_free(&g_store_prev[i]);
    for (int i = 0; i < g_store.n && i < 64; i++) {                /* the small pictures, one by one */
        if (!g_store.e[i].preview[0]) continue;
        snprintf(M.detail, sizeof M.detail, "%s", g_store.e[i].name);
        M.frac = (float)i / (float)g_store.n;
        render();
        uint8_t *pb; size_t pl;
        char perr[100], cpath[300];                                 /* previews are cached on the SD card, keyed by the package hash */
        snprintf(cpath, sizeof cpath, "%s/cache/%s_%.12s.t3x", BASE, g_store.e[i].id, g_store.e[i].sha256);
        if (fsu_read_file(cpath, &pb, &pl) == 0) { gx_preview_load(&g_store_prev[i], pb, pl); free(pb); continue; }
        if (net_get(g_store.e[i].preview, &pb, &pl, 40000, NULL, NULL, perr, sizeof perr) == 0) {
            if (gx_preview_load(&g_store_prev[i], pb, pl) == 0) fsu_write_file(cpath, pb, pl);
            free(pb);
        }
    }
    close_progress();
    say(COL_GOOD, "%d mod(s) in the store%s", g_store.n, main_ok || !ns ? "" : " (community store unreachable)");
}

#define PERSONAL_STORE_URL "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main/personal/index.json"

static void add_source(const char *url) {
    char srcs[4][200];
    int ns = read_sources(srcs);
    for (int i = 0; i < ns; i++) if (!strcmp(srcs[i], url)) { say(COL_DIM, "Already in the list"); fetch_store(); return; }
    if (ns >= 4) { open_message("Too many local stores", "At most 4. Type clear to remove them all first."); return; }
    char out[1000] = "";
    for (int i = 0; i < ns; i++) { size_t l = strlen(out); snprintf(out + l, sizeof out - l, "%s\n", srcs[i]); }
    { size_t l = strlen(out); snprintf(out + l, sizeof out - l, "%s\n", url); }
    if (fsu_write_file(SOURCES_FILE, (const uint8_t *)out, strlen(out)) != 0) { open_message("Cannot save the list", SOURCES_FILE); return; }
    say(COL_GOOD, "Local store added: %s", url);
    fetch_store();
}

static void add_local_store(void) {
    SwkbdState sw;
    char in[120] = "";
    swkbdInit(&sw, SWKBD_TYPE_NORMAL, 2, 100);
    swkbdSetHintText(&sw, "PC address 192.168.1.20, a link, or gh:user/repo/branch/folder");
    swkbdSetValidation(&sw, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    if (swkbdInputText(&sw, in, sizeof in) != SWKBD_BUTTON_CONFIRM) return;
    if (!strcmp(in, "clear")) { fsu_remove(SOURCES_FILE); say(COL_DIM, "Local stores removed"); fetch_store(); return; }
    char url[200];
    if (!strncmp(in, "gh:", 3)) snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s", in + 3);          /* gh:user/repo/branch/folder */
    else if (strstr(in, "://")) snprintf(url, sizeof url, "%s", in);
    else snprintf(url, sizeof url, "http://%s%s", in, strchr(in, ':') ? "" : ":8000");
    size_t ul = strlen(url);
    while (ul && url[ul - 1] == '/') url[--ul] = 0;
    if (!strstr(url, "/index.json") && ul + 12 < sizeof url) strcat(url, "/index.json");
    if (!url_allowed(url, 1)) {
        open_message("Not an address I can use", "Type the address of your PC on your Wi-Fi, like 192.168.1.20 (10.x.x.x, 172.16-31.x.x or 192.168.x.x), or an https:// link.");
        return;
    }
    add_source(url);
}

static void install_store(int i) {
    const StoreEntry *e = &g_store.e[i];
    open_progress(e->name);
    uint8_t *buf; size_t len;
    char err[200] = "";
    if (net_get(e->url, &buf, &len, 16 * 1024 * 1024, net_cb, NULL, err, sizeof err) != 0) { close_progress(); open_message("Download failed", err); return; }
    if (store_check_package(e, buf, len, err, sizeof err) != 0) { free(buf); close_progress(); open_message("Package rejected", err); return; }
    char path[400];
    snprintf(path, sizeof path, "%s/%s.sdmod", MODS_DIR, e->id);
    int w = fsu_write_file(path, buf, len);
    free(buf);
    if (w != 0) { close_progress(); open_message("Cannot save the mod", path); return; }
    ModSrc *s = modsrc_open(path);
    ModMeta *meta = (ModMeta *)malloc(sizeof *meta);              /* 19 KB: heap, not the small console stack */
    if (!meta) { fsu_remove(path); close_progress(); open_message("Out of memory", "Cannot check the package."); return; }
    int ok = s && mgr_validate(s, g_game, err, sizeof err) == 0 && mgr_read_meta(s, meta, err, sizeof err) == 0;
    if (ok && strcmp(meta->id, e->id) != 0) { snprintf(err, sizeof err, "the package id does not match the store entry"); ok = 0; }
    modsrc_close(s);
    free(meta);
    close_progress();
    if (!ok) { fsu_remove(path); open_message("The mod was refused", err); return; }
    reload_mods();
    int m = find_mod(e->id);
    if (m >= 0) { g_mods.items[m].enabled = 1; g_dirty = 1; }
    say(COL_GOOD, "Installed %s. Press START to apply.", e->name);
}

/* ---- app self update ---- */
static int g_updated;                       /* an update was installed during this run: the new code only runs after a restart */

static void check_update(int quiet) {
    if (envIsHomebrew()) {                       /* a .3dsx: the update would install the CIA, and this copy would keep asking */
        if (!quiet) open_message("Open it from the HOME menu", "This copy runs from the Homebrew Launcher (.3dsx). Updates install the HOME menu version (the CIA): close this one and open the Mod Manager from its HOME menu icon. You can delete the old .3dsx.");
        return;
    }
    if (g_updated) { if (!quiet) open_message("Already updated", "The new version is installed. Close the manager and open it again from the HOME menu."); return; }
    if (!quiet) open_progress("Looking for updates");
    uint8_t *buf; size_t len;
    char err[200] = "";
    if (net_get(APP_MANIFEST_URL, &buf, &len, 64 * 1024, NULL, NULL, err, sizeof err) != 0) {
        if (!quiet) { close_progress(); open_message("Update check failed", err); }
        return;
    }
    int rc = updater_parse((const char *)buf, len, &g_upd, err, sizeof err);
    free(buf);
    if (!quiet) close_progress();
    if (rc != 0) { if (!quiet) open_message("Update check failed", err); return; }
    if (version_cmp(g_upd.version, APP_VERSION) <= 0) { if (!quiet) say(COL_GOOD, "Up to date (v%s)", APP_VERSION); return; }
    char msg[400];
    snprintf(msg, sizeof msg, "Version %s is out (you have %s). %s Install it now?", g_upd.version, APP_VERSION, g_upd.notes);
    open_confirm("Update available", msg, A_UPDATE, 0);
}

static void do_update(void) {
    open_progress("Downloading the update");
    uint8_t *buf; size_t len;
    char err[200] = "";
    if (net_get(g_upd.url, &buf, &len, 8 * 1024 * 1024, net_cb, NULL, err, sizeof err) != 0) { close_progress(); open_message("Download failed", err); return; }
    if (updater_check_cia(&g_upd, buf, len, err, sizeof err) != 0) { free(buf); close_progress(); open_message("Update rejected", err); return; }
    snprintf(M.title, sizeof M.title, "Installing the update");
    M.detail[0] = 0; M.frac = 1.0f;
    render();
    int rc = cia_install(buf, len, err, sizeof err);
    int saved = 0;
    int already = rc != 0 && strstr(err, "already installed") != NULL;
    if (rc != 0 && !already) saved = fsu_write_file("sdmc:/SDSW-Mod-Manager.cia", buf, len) == 0;      /* keep the verified file: FBI can install it */
    free(buf);
    close_progress();
    if (rc != 0) {
        char m[300];
        if (already) snprintf(m, sizeof m, "%s.", err);
        else snprintf(m, sizeof m, "%s. %s", err, saved ? "The new version was saved as SDSW-Mod-Manager.cia at the root of the SD card: install it with FBI (SD > that file > Install)." : "Could not save it either.");
        open_message("Automatic install failed", m);
        return;
    }
    g_updated = 1;
    open_confirm("Updated!", "The new version is installed. Leave the manager now? Open it again from the HOME menu to use the new version.", A_QUIT, 0);
}

/* a remote choice (a track, say) is only downloaded when the user picks it in the chooser */
static void opt_download(void) {
    if (g_dl_mod < 0 || g_dl_mod >= g_mods.n) return;
    ModItem *mi = &g_mods.items[g_dl_mod];
    const ModOption *po = &mi->meta.opt[g_dl_o];
    const ModChoice *pc = &po->ch[g_dl_row];
    if (url_is_lan_http(pc->rurl) && !lan_host_listed(pc->rurl)) { open_message("Download refused", "This address is not one of the local stores you added in Tools."); return; }
    open_progress(pc->name);
    uint8_t *buf; size_t len;
    char err[200] = "";
    if (net_get(pc->rurl, &buf, &len, (size_t)pc->rsize + 4096, net_cb, NULL, err, sizeof err) != 0) { close_progress(); open_message("Download failed", err); return; }
    char hex[65];
    sha256_hex(buf, len, hex);
    if (len != pc->rsize || strcmp(hex, pc->rsha) != 0) { free(buf); close_progress(); open_message("Download refused", "The file does not match the size and hash announced by the store."); return; }
    char cp[500];
    mgr_remote_cache_path(&mi->meta, g_dl_o, g_dl_row, cp, sizeof cp);
    int w = fsu_write_file(cp, buf, len);
    free(buf);
    close_progress();
    if (w != 0) { open_message("Cannot save the file", cp); return; }
    mi->sel[g_dl_o] = g_dl_row;
    mi->enabled = 1;
    g_dirty = 1;
    say(COL_GOOD, "%s: %s downloaded. Mod on, press START to apply.", po->name, pc->name);
}

static void remove_mod(int i) {
    if (i < 0 || i >= g_mods.n) return;
    const char *p = g_mods.items[i].path;
    size_t l = strlen(p);
    if (l > 6 && !strcmp(p + l - 6, ".sdmod")) {
        if (g_mods.items[i].enabled) g_dirty = 1;
        fsu_remove(p);
        say(COL_DIM, "Removed %s", g_mods.items[i].meta.name);
        reload_mods();
        if (g_sel[TAB_MODS] >= g_mods.n) g_sel[TAB_MODS] = g_mods.n ? g_mods.n - 1 : 0;
    } else {
        say(COL_BRASS, "Folder mods must be deleted by hand");
    }
}

static void run_tool(int t) {
    switch (t) {
        case T_APPLY: do_apply(); break;
        case T_ALLOFF:
            for (int i = 0; i < g_mods.n; i++) g_mods.items[i].enabled = 0;
            do_apply();
            break;
        case T_REFRESH: fetch_store(); break;
        case T_UPDATE: pend(PA_UPDCHECK, 0, 0); break;
        case T_LOCAL: pend(PA_LOCAL, 0, 0); break;
        case T_PERSONAL: pend(PA_PERSONAL, 0, 0); break;
        case T_RESET: open_confirm("Reset the overlay", "This deletes every file in the game's Luma romfs folder, including files not made by this app. Continue?", A_RESET_OVERLAY, 0); break;
        case T_ABOUT: {
            char t2[400];
            snprintf(t2, sizeof t2, "%s", game_status());
            open_message("Game files", t2);
            break;
        }
    }
}

static void confirmed(int act, int arg) {
    switch (act) {
        case A_REMOVE_MOD: remove_mod(arg); break;
        case A_RESET_OVERLAY:
            rmtree(OVERLAY);
            mgr_save_state(STATE, &g_mods, NULL, NULL, 0);
            reload_mods();
            g_dirty = 0;
            say(COL_GOOD, "Overlay folder emptied");
            break;
        case A_QUIT: g_quit = 1; break;
        case A_UPDATE: do_update(); break;
    }
}

static void primary(void) {
    int i = g_sel[g_tab];
    if (g_tab == TAB_MODS && i < g_mods.n) {
        ModItem *m = &g_mods.items[i];
        if (!m->valid) { open_message(m->meta.name, m->problem); return; }
        m->enabled = !m->enabled;
        g_dirty = 1;
    } else if (g_tab == TAB_STORE) {
        if (g_store_state != 1) fetch_store();
        else if (i < g_store.n) {
            const StoreEntry *e = &g_store.e[i];
            int m = find_mod(e->id);
            if (m >= 0 && version_cmp(g_mods.items[m].meta.version, e->version) >= 0) { say(COL_DIM, "Already installed"); return; }
            install_store(i);
        }
    } else if (g_tab == TAB_TOOLS) {
        run_tool(i);
    }
}

static void run_pending(void) {
    int k = pa, a = pa_act, b = pa_arg;
    pa = PA_NONE;
    if (k == PA_PRIMARY) primary();
    else if (k == PA_APPLY) do_apply();
    else if (k == PA_FETCH) fetch_store();
    else if (k == PA_CONFIRMED) confirmed(a, b);
    else if (k == PA_UPDCHECK) check_update(0);
    else if (k == PA_UPDCHECK_QUIET) check_update(1);
    else if (k == PA_OPT_DL) opt_download();
    else if (k == PA_LOCAL) add_local_store();
    else if (k == PA_PERSONAL) add_source(PERSONAL_STORE_URL);
}

static void request_quit(void) {
    if (g_dirty) open_confirm("Quit", "Some changes were not applied (START applies them). Quit anyway?", A_QUIT, 0);
    else open_confirm("Quit", "Leave the mod manager?", A_QUIT, 0);
}

/* ------------------------------------------------------------------ input */

static void keep_visible(void) {
    int i = g_sel[g_tab];
    float top = (float)i * ROW_H, bot = top + ROW_H, viewh = (float)(SCR_H - LIST_Y - 4);
    if (top < g_scroll_t[g_tab]) g_scroll_t[g_tab] = top;
    if (bot > g_scroll_t[g_tab] + viewh) g_scroll_t[g_tab] = bot - viewh;
    float mx = (float)item_count(g_tab) * ROW_H - viewh;
    g_scroll_t[g_tab] = clampf(g_scroll_t[g_tab], 0, mx > 0 ? mx : 0);
}

static void switch_tab(int t) {
    int nt = (t + NTABS) % NTABS;
    if (nt == g_tab) return;
    g_tab_dir = t > g_tab ? 1 : -1;                     /* lists slide in the direction of travel */
    g_tab_prev = g_tab;
    g_tab_t = 0;
    g_enter_t[nt] = 0;
    g_tab = nt;
    if (g_tab == TAB_STORE && g_store_state == 0) pend(PA_FETCH, 0, 0);
}

static void tap(int x, int y) {
    if (y < TAB_H) { switch_tab(x * NTABS / SCR_BW); return; }
    int i = (int)((y - LIST_Y + g_scroll[g_tab]) / ROW_H);
    if (i < 0 || i >= item_count(g_tab)) return;
    if (i == g_sel[g_tab]) { g_press = 1.0f; pend(PA_PRIMARY, 0, 0); }
    else g_sel[g_tab] = i;
}

static void update(float dt) {
    u32 kd = hidKeysDown(), kr = hidKeysDownRepeat(), kh = hidKeysHeld(), ku = hidKeysUp();
    touchPosition tp;
    hidTouchRead(&tp);
    gx_bg_update(dt);
    if (toast.t > 0) { toast.t -= dt; toast.in = clampf(toast.in + dt / 0.3f, 0, 1); }
    g_tab_t = clampf(g_tab_t + dt / 0.32f, 0, 1);
    for (int k = 0; k < NTABS; k++) g_enter_t[k] += dt;
    for (int k = 0; k < g_mods.n && k < 256; k++) g_knob[k] = approach(g_knob[k], g_mods.items[k].enabled ? 1.0f : 0.0f, dt, 16.0f);
    g_press = approach(g_press, 0, dt, 7.0f);
    {
        int key = g_tab * 100000 + g_sel[g_tab];
        if (key != g_detail_key) { g_detail_key = key; g_detail_t = 0; }
        g_detail_t += dt;
    }
    if (g_celebrate > 0) g_celebrate -= dt;
    g_tabx = approach(g_tabx, (float)g_tab * (SCR_BW / (float)NTABS), dt, 18.0f);
    for (int t = 0; t < NTABS; t++) {
        g_scroll[t] = approach(g_scroll[t], g_scroll_t[t], dt, 18.0f);
        g_selpos[t] = approach(g_selpos[t], (float)g_sel[t] * ROW_H, dt, 22.0f);
    }

    if (M.kind == M_OPTIONS) {                           /* keep the chosen tile in view */
        float rowy = (float)(g_opt_row / 4) * 60.0f;
        if (rowy < g_opt_scroll_t) g_opt_scroll_t = rowy;
        if (rowy + 56.0f > g_opt_scroll_t + 174.0f) g_opt_scroll_t = rowy + 56.0f - 174.0f;
        g_opt_scroll = approach(g_opt_scroll, g_opt_scroll_t, dt, 16.0f);
    }
    if (M.kind != M_NONE) {
        float target = M.closing ? 0.0f : 1.0f;
        M.t = approach(M.t, target, dt, 16.0f);
        if (M.closing && M.t < 0.03f) { if (M.kind == M_OPTIONS) opt_free(); M.kind = M_NONE; M.closing = 0; }
        if (M.kind == M_CONFIRM && !M.closing) {
            int yes = (kd & KEY_A) != 0, no = (kd & KEY_B) != 0;
            if (kd & KEY_TOUCH) {
                if (tp.px >= 168 && tp.px < 296 && tp.py >= 170 && tp.py < 208) yes = 1;
                if (tp.px >= 24 && tp.px < 152 && tp.py >= 170 && tp.py < 208) no = 1;
            }
            if (yes) { M.closing = 1; pend(PA_CONFIRMED, M.act, M.arg); }
            else if (no) M.closing = 1;
        } else if (M.kind == M_MESSAGE && !M.closing) {
            if ((kd & (KEY_A | KEY_B | KEY_START)) || (kd & KEY_TOUCH)) M.closing = 1;
        } else if (M.kind == M_OPTIONS && !M.closing) {
            ModItem *mi = &g_mods.items[g_opt_mod];
            const ModOption *po = &mi->meta.opt[g_opt_o];
            int nch = po->nch;
            if ((kr & KEY_RIGHT) && g_opt_row + 1 < nch) g_opt_row++;
            if ((kr & KEY_LEFT) && g_opt_row > 0) g_opt_row--;
            if (kr & KEY_DOWN) g_opt_row = g_opt_row + 4 < nch ? g_opt_row + 4 : nch - 1;
            if ((kr & KEY_UP) && g_opt_row >= 4) g_opt_row -= 4;
            if ((kd & KEY_R) && g_opt_o + 1 < mi->meta.nopt) opt_load(g_opt_mod, g_opt_o + 1);
            if ((kd & KEY_L) && g_opt_o > 0) opt_load(g_opt_mod, g_opt_o - 1);
            po = &mi->meta.opt[g_opt_o];
            if ((kd & KEY_Y) && po->on_hull) g_opt_sub = (g_opt_sub + 1 + (int)(svcGetSystemTick() % 34)) % 36;
            int ok = (kd & KEY_A) != 0;
            if (kd & KEY_TOUCH) {
                if (tp.py >= 208) {
                    if (tp.px < 104) M.closing = 1;
                    else if (tp.px >= 216) ok = 1;
                    else if (po->on_hull) g_opt_sub = (g_opt_sub + 1 + (int)(svcGetSystemTick() % 34)) % 36;
                } else if (tp.py >= 34 && tp.py < 208) {
                    for (int idx = 0; idx < po->nch; idx++) {
                        float tx = 6 + (float)(idx % 4) * 78, ty = 34 + (float)(idx / 4) * 60 - g_opt_scroll;
                        if (tp.px >= tx && tp.px < tx + 74 && tp.py >= ty && tp.py < ty + 56) { if (idx == g_opt_row) ok = 1; g_opt_row = idx; break; }
                    }
                }
            }
            if (M.closing) ok = 0;                               /* touched Back */
            if (ok && po->ch[g_opt_row].remote && !g_opt_cached[g_opt_row]) {   /* fetch it only now, after the chooser has closed */
                g_dl_mod = g_opt_mod; g_dl_o = g_opt_o; g_dl_row = g_opt_row;
                M.closing = 1;
                pend(PA_OPT_DL, 0, 0);
            } else if (ok) {
                if (mi->sel[g_opt_o] != g_opt_row || !mi->enabled) g_dirty = 1;
                mi->sel[g_opt_o] = g_opt_row;
                mi->enabled = 1;                                   /* picking a choice means you want the mod */
                M.closing = 1;
                say(COL_GOOD, "%s: %s. Mod on, press START to apply.", po->name, po->ch[g_opt_row].name);
            } else if (kd & KEY_B) M.closing = 1;
        }
        return;
    }

    int n = item_count(g_tab);
    if (kd & KEY_R) switch_tab(g_tab + 1);
    if (kd & KEY_L) switch_tab(g_tab - 1);
    if ((kr & KEY_DOWN) && g_sel[g_tab] + 1 < n) { g_sel[g_tab]++; keep_visible(); }
    if ((kr & KEY_UP) && g_sel[g_tab] > 0) { g_sel[g_tab]--; keep_visible(); }
    if (kd & KEY_A) { g_press = 1.0f; pend(PA_PRIMARY, 0, 0); }
    if ((kd & KEY_X) && g_tab == TAB_MODS && g_sel[TAB_MODS] < g_mods.n) {
        open_confirm("Remove mod", "Delete this mod's package from the SD card? (the overlay changes after the next apply)", A_REMOVE_MOD, g_sel[TAB_MODS]);
    }
    if ((kd & KEY_Y) && g_tab == TAB_MODS && g_sel[TAB_MODS] < g_mods.n && g_mods.items[g_sel[TAB_MODS]].valid && g_mods.items[g_sel[TAB_MODS]].meta.nopt) open_options(g_sel[TAB_MODS]);
    else if ((kd & (KEY_Y | KEY_START))) pend(PA_APPLY, 0, 0);
    if (kd & KEY_B) request_quit();

    if (kd & KEY_TOUCH) { tc.down = 1; tc.drag = 0; tc.sx = tp.px; tc.sy = tc.ly = tp.py; g_vel = 0; }
    if ((kh & KEY_TOUCH) && tc.down) {
        if (!tc.drag && abs(tp.py - tc.sy) > 8 && tc.sy >= TAB_H) tc.drag = 1;
        if (tc.drag) {
            g_scroll_t[g_tab] -= (float)(tp.py - tc.ly);
            g_scroll[g_tab] = g_scroll_t[g_tab];
            g_vel = g_vel * 0.5f + (-(float)(tp.py - tc.ly) / dt) * 0.5f;
        }
        tc.ly = tp.py;
    }
    if ((ku & KEY_TOUCH) && tc.down) { if (!tc.drag) tap(tc.sx, tc.sy); tc.down = 0; }
    if (!(kh & KEY_TOUCH)) {
        g_scroll_t[g_tab] += g_vel * dt;
        g_vel *= expf(-5.0f * dt);
        if (fabsf(g_vel) < 4.0f) g_vel = 0;
        float viewh = (float)(SCR_H - LIST_Y - 4), mx = (float)n * ROW_H - viewh;
        if (mx < 0) mx = 0;
        if (g_scroll_t[g_tab] < 0 || g_scroll_t[g_tab] > mx) g_scroll_t[g_tab] = approach(g_scroll_t[g_tab], clampf(g_scroll_t[g_tab], 0, mx), dt, 14.0f);
    }
}

/* ------------------------------------------------------------------ drawing */

/* the game's submarine icons face left: everything that moves, moves bow first (right to left) */

#define C_GLASS_T   RGBA(56, 30, 106, 238)
#define C_GLASS_B   RGBA(26, 12, 56, 238)
#define C_INK       RGBA(18, 6, 38, 255)
#define C_SHEEN     RGBA(255, 255, 255, 30)
#define C_RIM       RGBA(160, 118, 240, 110)
#define C_SONAR     RGBA(120, 245, 180, 255)

static void panel(float x, float y, float w, float h, int r, float a) {
    gx_shadow_rrect(x, y, w, h, r, 3);
    gx_rrect_grad(x, y, w, h, r, col_alpha(C_GLASS_T, a), col_alpha(C_GLASS_B, a));
    gx_rect(x + r, y + 1, w - 2 * r, 1, col_alpha(C_SHEEN, a));
    gx_rrect_outline(x, y, w, h, r, col_alpha(C_RIM, a));
}

/* a small label; returns its width */
static float chip(float x, float y, const char *s, u32 c, int filled, float a) {
    float w = gx_text_w(s, 0.36f) + 12;
    if (filled) {
        gx_rrect(x, y, w, 15, 7, col_alpha(c, a));
        gx_text(x + w / 2, y + 1, 0.36f, col_alpha(C_INK, a), TX_CENTER, s);
    } else {
        gx_rrect(x, y, w, 15, 7, col_alpha(c, 0.16f * a));
        gx_rrect_outline(x, y, w, 15, 7, col_alpha(c, 0.75f * a));
        gx_text(x + w / 2, y + 1, 0.36f, col_alpha(c, a), TX_CENTER, s);
    }
    return w;
}

static void draw_toggle(float x, float y, float k, float a) {
    gx_rrect(x, y, 40, 20, 10, col_alpha(col_mix(RGBA(62, 44, 96, 255), COL_ACCENT, k), a));
    gx_rrect(x + 2, y + 2, 36, 7, 4, col_alpha(RGBA(255, 255, 255, 26), a));
    float kx = x + 10 + 20 * k;
    gx_circle(kx, y + 11, 8, col_alpha(RGBA(0, 0, 0, 70), a));
    gx_circle(kx, y + 10, 8, col_alpha(RGBA(248, 244, 255, 255), a));
    gx_circle(kx, y + 10, 3, col_alpha(col_mix(RGBA(170, 160, 200, 255), COL_ACCENT, k), a));
}

static void draw_gear(float cx, float cy, float r, u32 c, float spin) {
    gx_circle(cx, cy, r * 0.72f, c);
    for (int k = 0; k < 8; k++) {
        float an = (float)k * 0.785398f + spin;
        gx_circle(cx + cosf(an) * r, cy + sinf(an) * r, r * 0.26f, c);
    }
    gx_circle(cx, cy, r * 0.32f, RGBA(34, 16, 70, 255));
}

static void arc(float cx, float cy, float r, float a0, float a1, float th, u32 c) {
    int n = 14;
    for (int k = 0; k < n; k++) {
        float p = a0 + (a1 - a0) * (float)k / n, q = a0 + (a1 - a0) * (float)(k + 1) / n;
        gx_line(cx + cosf(p) * r, cy + sinf(p) * r, cx + cosf(q) * r, cy + sinf(q) * r, th, c);
    }
}

static void star(float cx, float cy, float r, u32 c) {
    for (int k = 0; k < 5; k++) {
        float a = -1.5708f + (float)k * 1.2566f, b = a + 0.6283f, d = a - 0.6283f;
        gx_tri(cx, cy, cx + cosf(a) * r, cy + sinf(a) * r, cx + cosf(b) * r * 0.42f, cy + sinf(b) * r * 0.42f, c);
        gx_tri(cx, cy, cx + cosf(a) * r, cy + sinf(a) * r, cx + cosf(d) * r * 0.42f, cy + sinf(d) * r * 0.42f, c);
    }
}

/* one picture per tool, drawn with lines so it stays crisp */
static void tool_icon(int t, float cx, float cy, float a, float spin) {
    u32 bg = t == T_RESET ? COL_BAD : t == T_APPLY ? COL_GOOD : t == T_PERSONAL || t == T_UPDATE ? COL_BRASS : COL_ACCENT;
    gx_circle(cx, cy, 12, col_alpha(bg, 0.2f * a));
    gx_ring(cx, cy, 12, 1.3f, col_alpha(bg, 0.9f * a));
    u32 c = col_alpha(COL_TEXT, a);
    switch (t) {
        case T_APPLY: gx_line(cx - 5, cy, cx - 1.5f, cy + 4, 2.2f, c); gx_line(cx - 1.5f, cy + 4, cx + 5.5f, cy - 4.5f, 2.2f, c); break;
        case T_ALLOFF: arc(cx, cy + 1, 5.5f, -1.0f, 4.15f, 1.8f, c); gx_line(cx, cy - 7, cx, cy - 1, 2.0f, c); break;
        case T_REFRESH: arc(cx, cy, 5.5f, 0.4f + spin, 5.2f + spin, 1.8f, c);
            gx_tri(cx + cosf(5.2f + spin) * 5.5f + 3, cy + sinf(5.2f + spin) * 5.5f, cx + cosf(5.2f + spin) * 5.5f - 3, cy + sinf(5.2f + spin) * 5.5f - 1,
                   cx + cosf(5.2f + spin) * 5.5f, cy + sinf(5.2f + spin) * 5.5f + 3.5f, c); break;
        case T_UPDATE: gx_line(cx, cy - 6, cx, cy + 3, 2.0f, c); gx_tri(cx - 4.5f, cy, cx + 4.5f, cy, cx, cy + 5, c); gx_rect(cx - 6, cy + 6, 12, 1.8f, c); break;
        case T_LOCAL: for (int k = 1; k <= 3; k++) arc(cx, cy + 5, 3.0f * k, 3.75f, 5.67f, 1.6f, c); gx_circle(cx, cy + 5, 1.4f, c); break;
        case T_PERSONAL: star(cx, cy + 0.5f, 7, c); break;
        case T_RESET: gx_rect(cx - 4, cy - 3, 8, 9, c); gx_rect(cx - 6, cy - 5.5f, 12, 1.8f, c); gx_rect(cx - 1.5f, cy - 7.5f, 3, 2, c);
            gx_rect(cx - 2, cy - 1, 1, 5, col_alpha(bg, a)); gx_rect(cx + 1, cy - 1, 1, 5, col_alpha(bg, a)); break;
        default: gx_circle(cx, cy - 4.5f, 1.6f, c); gx_rect(cx - 1, cy - 1.5f, 2.2f, 7.5f, c); break;
    }
}

/* a few bubbles leaving the stern (right end) of a submarine drawn at x..x+w */
static void stern_bubbles(float x, float w, float y, float h, float t, float a, int seed) {
    for (int k = 0; k < 4; k++) {
        float age = fmodf(t * 0.9f + (float)k * 0.25f + (float)seed * 0.37f, 1.0f);
        float bx = x + w + 2 + age * 10.0f + (float)(k & 1) * 3.0f;
        float by = y + h * 0.55f - age * 14.0f;
        gx_circle(bx, by, 1.2f + age * 1.6f, RGBA(220, 200, 255, (u8)(150 * a * (1.0f - age))));
    }
}

/* sonar screen: grid, sweep, ping ring */
static void draw_sonar(float x, float y, float w, float h, float t) {
    float cx = x + w / 2, cy = y + h / 2;
    gx_rrect(x, y, w, h, 7, RGBA(8, 3, 22, 240));
    for (int k = 1; k < 4; k++) gx_rect(x + 6, y + h * k / 4.0f, w - 12, 1, RGBA(182, 116, 255, 24));
    for (int k = 1; k < 8; k++) gx_rect(x + w * k / 8.0f, y + 5, 1, h - 10, RGBA(182, 116, 255, 20));
    float rx = w / 2 - 8, ry = h / 2 - 6;
    float ang = t * 1.6f;
    for (int k = 0; k < 7; k++) {
        float an = ang - (float)k * 0.09f;
        gx_line(cx, cy, cx + cosf(an) * rx, cy + sinf(an) * ry, 1.5f, RGBA(182, 116, 255, (u8)(110 - k * 15)));
    }
    float r = fmodf(t * 0.55f, 1.0f);
    for (int k = 0; k < 36; k++) {
        float an = (float)k * 6.2832f / 36.0f;
        gx_circle(cx + cosf(an) * rx * r, cy + sinf(an) * ry * r, 1.0f, RGBA(220, 190, 255, (u8)(140 * (1.0f - r))));
    }
}

/* a framed screen with brass screws: the "periscope monitor" of the top screen */
static void monitor_frame(float x, float y, float w, float h) {
    gx_shadow_rrect(x, y, w, h, 10, 4);
    gx_rrect_grad(x, y, w, h, 10, RGBA(98, 72, 144, 255), RGBA(38, 22, 70, 255));
    gx_rrect_outline(x, y, w, h, 10, RGBA(200, 160, 255, 110));
    gx_rrect(x + 4, y + 4, w - 8, h - 8, 7, RGBA(6, 2, 16, 255));
    const float sx[4] = { x + 3.5f, x + w - 3.5f, x + 3.5f, x + w - 3.5f }, sy[4] = { y + 3.5f, y + 3.5f, y + h - 3.5f, y + h - 3.5f };
    for (int k = 0; k < 4; k++) {
        gx_circle(sx[k], sy[k], 2.4f, RGBA(230, 176, 80, 255));
        gx_line(sx[k] - 1.4f, sy[k] - 1.4f, sx[k] + 1.4f, sy[k] + 1.4f, 0.8f, RGBA(110, 70, 20, 255));
    }
}

static void monitor_glass(float x, float y, float w, float h) {
    for (float yy = y + 5; yy < y + h - 5; yy += 3) gx_rect(x + 5, yy, w - 10, 1, RGBA(0, 0, 0, 34));
    gx_tri(x + 6, y + 6, x + w * 0.42f, y + 6, x + 6, y + h * 0.6f, RGBA(255, 255, 255, 12));
}

static float row_alpha(int tab, int i) {
    float e = clampf((g_enter_t[tab] - (float)i * 0.035f) / 0.22f, 0, 1);
    return ease_out_cubic(e);
}

/* the name of the choice a mod uses for its first option, or "" */
static const char *mod_choice_name(const ModItem *m) {
    if (!m->valid || !m->meta.nopt) return "";
    const ModOption *po = &m->meta.opt[0];
    return po->ch[m->sel[0] >= 0 && m->sel[0] < po->nch ? m->sel[0] : 0].name;
}

static void draw_row(int tab, int i, float x, float y, float w, float h, float a, int selected) {
    char sub[200];
    float t = (float)gx_time();
    panel(x, y, w, h, 8, a);
    if (tab == TAB_MODS || tab == TAB_STORE) {
        int icon, dim = 0;
        const char *name, *author, *version;
        if (tab == TAB_MODS) {
            const ModItem *m = &g_mods.items[i];
            icon = icon_of(m->meta.id, m->meta.icon); dim = !m->enabled; name = m->meta.name; author = m->meta.author; version = m->meta.version;
        } else {
            const StoreEntry *e = &g_store.e[i];
            icon = icon_of(e->id, e->icon); name = e->name; author = e->author; version = e->version;
        }
        const GxPreview *pv = i < 64 ? (tab == TAB_MODS ? &g_mod_prev[i] : &g_store_prev[i]) : NULL;
        gx_rrect(x + 5, y + 4, 68, h - 8, 5, col_alpha(RGBA(8, 3, 20, 255), a));
        if (pv && pv->ok) gx_preview_draw(pv, x + 7, y + 5, 64, h - 10, dim ? a * 0.5f : a);
        else {
            float bob = selected ? sinf(t * 2.4f) * 1.2f : 0.0f;
            gx_img(SH_ICONS, IC_SUB(icon), x + 10, y + (h - 19) / 2 + bob, 56, 19, a, dim);
            if (selected && !dim) stern_bubbles(x + 10, 56, y + (h - 19) / 2 + bob, 19, t, a * 0.8f, i);
        }
        gx_rrect_outline(x + 5, y + 4, 68, h - 8, 5, col_alpha(RGBA(190, 150, 255, 90), a));
        if (tab == TAB_MODS) {
            const ModItem *m = &g_mods.items[i];
            const char *cn = mod_choice_name(m);
            if (cn[0]) snprintf(sub, sizeof sub, "%s  -  %s", cn, author);
            else snprintf(sub, sizeof sub, "%s  -  v%s", author, version);
            gx_text_fit(x + 80, y + 5, 160, 0.5f, col_alpha(m->valid ? COL_TEXT : COL_BAD, a), TX_LEFT, name);
            gx_text_fit(x + 80, y + 23, 160, 0.38f, col_alpha(m->valid ? (cn[0] ? COL_ACCENT : COL_DIM) : COL_BAD, a), TX_LEFT, m->valid ? sub : m->problem);
            if (m->valid) draw_toggle(x + w - 50, y + (h - 20) / 2, i < 256 ? g_knob[i] : (float)m->enabled, a);
            else chip(x + w - 52, y + (h - 15) / 2, "ERROR", COL_BAD, 1, a);
        } else {
            const StoreEntry *e = &g_store.e[i];
            snprintf(sub, sizeof sub, "%s  -  v%s", author, version);
            gx_text_fit(x + 80, y + 5, 150, 0.5f, col_alpha(COL_TEXT, a), TX_LEFT, name);
            gx_text_fit(x + 80, y + 23, 150, 0.38f, col_alpha(COL_DIM, a), TX_LEFT, sub);
            int m = find_mod(e->id);
            const char *s; u32 c; int filled = 1;
            if (m < 0) { s = "GET"; c = COL_ACCENT; }
            else if (version_cmp(g_mods.items[m].meta.version, e->version) < 0) { s = "UPDATE"; c = col_mix(COL_BRASS, RGBA(255, 240, 200, 255), 0.3f + 0.3f * sinf(t * 4.0f)); }
            else { s = "INSTALLED"; c = COL_GOOD; filled = 0; }
            float cw = gx_text_w(s, 0.36f) + 12;
            chip(x + w - 8 - cw, y + (h - 15) / 2, s, c, filled, a);
        }
    } else {
        tool_icon(i, x + 22, y + h / 2, a, selected ? t * 2.0f : 0.0f);
        gx_text_fit(x + 42, y + 6, 220, 0.5f, col_alpha(i == T_RESET ? COL_BAD : COL_TEXT, a), TX_LEFT, TOOL_NAMES[i]);
        static const char *const small[NTOOLS] = { "rebuild the overlay", "back to the normal game", "download the list again", "this app",
                                                    "a PC on your Wi-Fi", "your own songs", "empties the Luma folder", "version, game files" };
        gx_text_fit(x + 42, y + 24, 220, 0.36f, col_alpha(COL_DIM, a), TX_LEFT, small[i]);
        float nudge = selected ? sinf(t * 5.0f) * 2.0f + 2.0f : 0.0f;
        gx_tri(x + w - 16 + nudge, y + h / 2 - 5, x + w - 16 + nudge, y + h / 2 + 5, x + w - 9 + nudge, y + h / 2, col_alpha(COL_DIM, a));
    }
}

static void draw_list(int tab, float xoff, float alpha, int active) {
    int n = item_count(tab);
    float base = LIST_Y - g_scroll[tab];
    float x = 7 + xoff, w = 300, h = ROW_H - 5;
    float t = (float)gx_time();
    if (tab == TAB_STORE && g_store_state != 1) {
        draw_sonar(SCR_BW / 2 - 70 + xoff, 58, 140, 70, t);
        gx_img(SH_ICONS, IC_CREW(6), SCR_BW / 2 - 18 + xoff, 74, 36, 36, alpha, false);
        gx_text(SCR_BW / 2 + xoff, 140, 0.52f, col_alpha(COL_TEXT, alpha), TX_CENTER, g_store_state == 2 ? "The store could not be reached." : "Press A to dive into the store.");
        if (g_store_state == 2) gx_text_fit(SCR_BW / 2 + xoff, 162, 280, 0.4f, col_alpha(COL_BAD, alpha), TX_CENTER, g_store_err);
        return;
    }
    if (n == 0) {
        draw_sonar(SCR_BW / 2 - 80 + xoff, 54, 160, 64, t);
        gx_img(SH_ICONS, IC_SUB(((int)(t / 4.0f)) % 36), SCR_BW / 2 - 32 + xoff, 76 + sinf(t * 2.0f) * 3.0f, 64, 22, alpha * 0.9f, false);
        gx_text(SCR_BW / 2 + xoff, 128, 0.52f, col_alpha(COL_TEXT, alpha), TX_CENTER, tab == TAB_MODS ? "No mods on board yet." : "The store is empty.");
        if (tab == TAB_MODS) {
            gx_text(SCR_BW / 2 + xoff, 150, 0.4f, col_alpha(COL_DIM, alpha), TX_CENTER, "Open the Store tab (R), or copy .sdmod files to");
            gx_text(SCR_BW / 2 + xoff, 166, 0.4f, col_alpha(COL_ACCENT, alpha), TX_CENTER, "sdmc:/3ds/SDSWModManager/mods/");
        }
        return;
    }
    /* the selection glow glides from row to row, under the cards */
    if (active && g_sel[tab] < n) {
        float y = base + g_selpos[tab];
        float glow = 0.35f + 0.3f * g_press + 0.1f * sinf(t * 3.0f);
        gx_rrect(x - 3, y - 3, w + 6, h + 6, 11, col_alpha(COL_ACCENT, glow * 0.5f * alpha));
    }
    for (int i = 0; i < n; i++) {
        float y = base + i * ROW_H;
        if (y > SCR_H || y + ROW_H < TAB_H) continue;
        float ra = alpha * row_alpha(tab, i);
        draw_row(tab, i, x + (1.0f - ra) * 24.0f, y, w, h, ra, active && i == g_sel[tab]);
    }
    if (active && g_sel[tab] < n) {
        float y = base + g_selpos[tab];
        gx_rrect_outline(x - 1, y - 1, w + 2, h + 2, 9, col_alpha(COL_ACCENT, alpha));
        gx_rrect(x - 1, y + 9, 3, h - 18, 1, col_alpha(COL_BRASS, alpha));
    }
    /* scroll bar */
    float viewh = (float)(SCR_H - LIST_Y - 4), total = (float)n * ROW_H;
    if (total > viewh + 1) {
        float bh = viewh * viewh / total, by = LIST_Y + (viewh - bh) * clampf(g_scroll[tab] / (total - viewh), 0, 1);
        gx_rrect(312 + xoff, LIST_Y, 3, viewh, 1, col_alpha(RGBA(255, 255, 255, 20), alpha));
        gx_rrect(312 + xoff, by, 3, bh, 1, col_alpha(COL_ACCENT, 0.8f * alpha));
    }
}

static void draw_tabs(void) {
    float t = (float)gx_time();
    gx_grad_v(0, 0, SCR_BW, TAB_H, RGBA(20, 8, 46, 252), RGBA(34, 16, 70, 250));
    gx_rect(0, TAB_H - 1, SCR_BW, 1, RGBA(160, 118, 240, 120));
    float tw = (SCR_BW - 12) / (float)NTABS;
    gx_rrect(6, 4, SCR_BW - 12, TAB_H - 9, 10, RGBA(8, 3, 22, 200));
    float hx = 6 + g_tabx * (SCR_BW - 12) / SCR_BW;
    gx_rrect_grad(hx + 2, 6, tw - 4, TAB_H - 13, 8, RGBA(200, 140, 255, 255), RGBA(130, 76, 220, 255));
    gx_rect(hx + 10, 7, tw - 20, 1, RGBA(255, 255, 255, 70));
    for (int k = 0; k < NTABS; k++) {
        float cx = 6 + tw * k + tw / 2;
        int on = k == g_tab;
        u32 c = on ? C_INK : COL_DIM;
        float bob = on ? sinf(t * 3.0f) * 1.0f : 0.0f;
        float lw = gx_text_w(TAB_NAMES[k], 0.48f);
        float ix = cx - (lw + 24) / 2;
        if (k == TAB_MODS) gx_img(SH_ICONS, IC_SUB(4), ix - 4, 10 + bob, 24, 8, on ? 1.0f : 0.6f, false);
        else if (k == TAB_STORE) gx_img(SH_ICONS, IC_CREW(6), ix + 1, 7 + bob, 15, 15, on ? 1.0f : 0.6f, false);
        else draw_gear(ix + 8, 14 + bob, 5.0f, on ? C_INK : col_alpha(COL_BRASS, 0.7f), on ? t * 1.2f : 0.0f);
        gx_text(ix + 24, 6, 0.48f, c, TX_LEFT, TAB_NAMES[k]);
        int cnt = k == TAB_MODS ? g_mods.n : k == TAB_STORE ? (g_store_state == 1 ? g_store.n : -1) : -1;
        if (cnt > 0) {
            char b[8];
            snprintf(b, sizeof b, "%d", cnt);
            float bw = gx_text_w(b, 0.32f) + 8;
            float bx = ix + 24 + lw + 3;
            gx_rrect(bx, 5, bw, 11, 5, on ? RGBA(30, 10, 60, 230) : RGBA(182, 116, 255, 150));
            gx_text(bx + bw / 2, 5, 0.32f, on ? COL_TEXT : C_INK, TX_CENTER, b);
        }
    }
}

static void draw_bottom(void) {
    gx_bg_draw(SCR_BW, SCR_H, g_scroll[g_tab] * 0.4f);
    if (g_tab_t < 1.0f && g_tab_prev >= 0) {
        float e = ease_in_out(g_tab_t);
        float out_a = clampf(1.0f - e * 2.2f, 0, 1), in_a = clampf((e - 0.3f) / 0.7f, 0, 1);   /* barely overlap */
        draw_list(g_tab_prev, -(float)g_tab_dir * e * 120.0f, out_a, 0);
        draw_list(g_tab, (float)g_tab_dir * (1.0f - e) * 120.0f, in_a, 1);
    } else {
        draw_list(g_tab, 0, 1.0f, 1);
    }
    draw_tabs();
}

static void hint_key(float *x, float y, const char *key, const char *label, int draw) {
    float kw = gx_text_w(key, 0.36f) + 10;
    if (kw < 16) kw = 16;
    if (draw) {
        gx_rrect(*x, y, kw, 16, 8, RGBA(182, 116, 255, 230));
        gx_rect(*x + 4, y + 1, kw - 8, 1, RGBA(255, 255, 255, 80));
        gx_text(*x + kw / 2, y + 1, 0.36f, C_INK, TX_CENTER, key);
        gx_text(*x + kw + 4, y + 1, 0.4f, COL_DIM, TX_LEFT, label);
    }
    *x += kw + 4 + gx_text_w(label, 0.4f) + 12;
}

static void draw_hints(void) {
    static const char *mods[][2] = { { "A", "on / off" }, { "X", "remove" }, { "START", "apply" }, { "L R", "tabs" } };
    static const char *store[][2] = { { "A", "install" }, { "START", "apply" }, { "L R", "tabs" }, { "B", "quit" } };
    static const char *tools[][2] = { { "A", "run" }, { "L R", "tabs" }, { "B", "quit" } };
    static const char *mods_opt[][2] = { { "A", "on / off" }, { "Y", "choose" }, { "START", "apply" }, { "X", "remove" } };
    static const char *chooser[][2] = { { "+", "pick" }, { "A", "choose" }, { "Y", "other sub" }, { "B", "back" } };
    static const char *chooser2[][2] = { { "+", "pick" }, { "A", "choose" }, { "B", "back" } };
    const char *(*h)[2] = g_tab == TAB_MODS ? mods : g_tab == TAB_STORE ? store : tools;
    int n = g_tab == TAB_TOOLS ? 3 : 4;
    if (g_tab == TAB_MODS && g_sel[TAB_MODS] < g_mods.n && g_mods.items[g_sel[TAB_MODS]].valid && g_mods.items[g_sel[TAB_MODS]].meta.nopt) h = mods_opt;
    if (M.kind == M_OPTIONS) {
        int hull = g_opt_mod < g_mods.n && g_mods.items[g_opt_mod].meta.opt[g_opt_o].on_hull;
        h = hull ? chooser : chooser2;
        n = hull ? 4 : 3;
    }
    float w = 0;
    for (int i = 0; i < n; i++) hint_key(&w, 0, h[i][0], h[i][1], 0);
    float x = (SCR_TW - (w - 12)) / 2;
    for (int i = 0; i < n; i++) hint_key(&x, 220, h[i][0], h[i][1], 1);
}

static void draw_header(float t) {
    gx_grad_v(0, 0, SCR_TW, 26, RGBA(20, 8, 46, 248), RGBA(36, 16, 74, 220));
    gx_rect(0, 25, SCR_TW, 1, RGBA(160, 118, 240, 140));
    gx_img(SH_ICONS, IC_SUB(4), 8, 8, 28, 10, 1.0f, false);
    gx_text(42, 4, 0.5f, COL_TEXT, TX_LEFT, "SDSW");
    gx_text(42 + gx_text_w("SDSW ", 0.5f), 4, 0.5f, COL_ACCENT, TX_LEFT, "MOD MANAGER");
    gx_text(42 + gx_text_w("SDSW MOD MANAGER  ", 0.5f), 7, 0.36f, COL_DIM, TX_LEFT, "v" APP_VERSION);
    const char *st; u32 sc; float lamp = 0.6f + 0.4f * sinf(t * 3.0f);
    if (g_dirty) { st = "NOT APPLIED"; sc = COL_BRASS; lamp = 0.5f + 0.5f * sinf(t * 7.0f); }
    else if (g_game) { st = game_source() == 2 ? "READY*" : "READY"; sc = C_SONAR; }
    else { st = "GAME NOT FOUND"; sc = COL_BAD; }
    int on = 0;
    for (int i = 0; i < g_mods.n; i++) on += g_mods.items[i].enabled;
    char cnt[24];
    snprintf(cnt, sizeof cnt, "%d ON", on);
    float sw = gx_text_w(st, 0.42f), cw = gx_text_w(cnt, 0.36f) + 12;
    float px = SCR_TW - 8 - sw - 24;
    gx_rrect(px, 5, sw + 22, 16, 8, RGBA(8, 3, 22, 220));
    gx_rrect_outline(px, 5, sw + 22, 16, 8, col_alpha(sc, 0.6f));
    gx_circle(px + 9, 13, 5.5f, col_alpha(sc, 0.25f * lamp));
    gx_circle(px + 9, 13, 3.0f, col_alpha(sc, 0.6f + 0.4f * lamp));
    gx_text(px + 16, 5, 0.42f, sc, TX_LEFT, st);
    chip(px - cw - 6, 5.5f, cnt, on ? COL_ACCENT : COL_DIM, 0, 1.0f);
}

/* the top screen while the chooser is open: the choice, big, on a submarine */
static void draw_stage(float t) {
    const ModItem *mi = &g_mods.items[g_opt_mod];
    const ModOption *po = &mi->meta.opt[g_opt_o];
    const ModChoice *pc = &po->ch[g_opt_row];
    float de = ease_out_cubic(clampf(M.t, 0, 1));
    char top[120];
    snprintf(top, sizeof top, "%s  -  %s", mi->meta.name, po->name);
    gx_text_fit(12, 30, 300, 0.46f, col_alpha(COL_DIM, de), TX_LEFT, top);
    char cnt[24];
    snprintf(cnt, sizeof cnt, "%d / %d", g_opt_row + 1, po->nch);
    gx_text(388, 30, 0.46f, col_alpha(COL_ACCENT, de), TX_RIGHT, cnt);
    monitor_frame(8, 48, 384, 112);
    draw_sonar(13, 53, 374, 102, t);
    const GxPreview *th = g_opt_row < MOD_MAX_CH ? &g_opt_thumb[g_opt_row] : NULL;
    if (po->on_hull) {
        float bob = sinf(t * 1.5f) * 2.0f, sw = 232, sh = 80;
        float sx = 200 - sw / 2 + (1.0f - de) * 60.0f, sy = 66 + bob;
        gx_img(SH_ICONS, IC_SUB(g_opt_sub), sx, sy, sw, sh, de, false);
        stern_bubbles(sx, sw, sy, sh, t, de, 5);
        const GxPreview *hp = g_opt_row < MOD_MAX_CH && g_opt_hull[g_opt_row].ok ? &g_opt_hull[g_opt_row] : th;
        if (hp && hp->ok) {
            float hx = sx + (float)HULL_ANCHOR[g_opt_sub][0] / 255.0f * sw, hy = sy + (float)HULL_ANCHOR[g_opt_sub][1] / 255.0f * sh;
            gx_preview_draw(hp, hx - 16, hy - 16, 32, 32, de);
        }
    } else if (th && th->ok) {
        float s = 84 + sinf(t * 2.0f) * 2.0f;
        for (int k = 0; k < 3; k++) gx_ring(200, 104, 50 + k * 10 + fmodf(t * 12.0f, 10.0f), 1.0f, RGBA(182, 116, 255, (u8)(60 - k * 18)));
        gx_preview_draw(th, 200 - s / 2, 104 - s / 2, s, s, de);
    }
    monitor_glass(8, 48, 384, 112);
    /* the choice: picture, name and what to expect */
    panel(8, 166, 384, 44, 8, de);
    gx_rrect(14, 170, 36, 36, 5, RGBA(8, 3, 20, 255));
    if (th && th->ok) gx_preview_draw(th, 16, 172, 32, 32, de);
    gx_text_fit(58, 168, 250, 0.58f, col_alpha(COL_TEXT, de), TX_LEFT, pc->name);
    int missing = pc->game[0] && !(th && th->ok);
    const char *what = missing ? "Not in the game files this app can read: copy textures/decal_* (see the README)"
                     : pc->game[0] ? "From your own game files - the hull shows it in white shades"
                     : pc->remote ? (g_opt_row < MOD_MAX_CH && g_opt_cached[g_opt_row] ? "Downloaded - ready to apply" : "Downloaded when you choose it")
                     : pc->empty ? "Nothing added: the game's own version"
                     : po->on_hull ? "New design - the hull shows it in white shades" : "";
    gx_text_fit(58, 190, 322, 0.38f, col_alpha(missing ? COL_BAD : pc->game[0] ? COL_BRASS : COL_DIM, de), TX_LEFT, what);
    if (g_opt_row == mi->sel[g_opt_o]) chip(384 - gx_text_w("CURRENT", 0.36f) - 12, 172, "CURRENT", COL_GOOD, 1, de);
}

static void draw_top(void) {
    float t = (float)gx_time();
    gx_bg_draw(SCR_TW, SCR_H, 0);

    /* ambient: submarines cruising bow first, behind everything */
    static const struct { float speed, y, w, a, phase; } lane[2] = { { 7, 150, 34, 0.25f, 0 }, { 13, 196, 46, 0.35f, 260 } };
    for (int k = 0; k < 2; k++) {
        float span = SCR_TW + lane[k].w + 40;
        float d = fmodf(t * lane[k].speed + lane[k].phase, span);
        float x = SCR_TW + 20 - d;
        float h = lane[k].w * 22.0f / 64.0f;
        int icon = ((int)((t * lane[k].speed + lane[k].phase) / span) * 7 + k * 11) % 36;
        float y = lane[k].y + sinf(t * 1.3f + k) * 2.5f;
        gx_img(SH_ICONS, IC_SUB(icon), x, y, lane[k].w, h, lane[k].a, false);
        stern_bubbles(x, lane[k].w, y, h, t + k, lane[k].a, k);
    }
    draw_header(t);

    if (M.kind == M_OPTIONS) {
        draw_stage(t);
    } else {
        /* what is selected */
        int i = g_sel[g_tab], n = item_count(g_tab);
        const char *title = "", *meta = "", *desc = "", *status = "", *optn = "", *optv = "", *tags = "";
        char metabuf[160] = "", descbuf[420] = "";
        u32 stc = COL_DIM;
        int thumb = -1, tool = -1, filled = 1;
        const GxPreview *pv = NULL;
        if (g_tab == TAB_MODS && i < n) {
            const ModItem *m = &g_mods.items[i];
            title = m->meta.name;
            snprintf(metabuf, sizeof metabuf, "by %s  -  v%s", m->meta.author, m->meta.version);
            meta = metabuf;
            desc = m->valid ? m->meta.desc : m->problem;
            if (!m->valid) { status = "PROBLEM"; stc = COL_BAD; }
            else if (m->enabled) { status = "ON"; stc = COL_GOOD; }
            else { status = "OFF"; stc = COL_DIM; filled = 0; }
            if (m->valid && m->meta.nopt) { optn = m->meta.opt[0].name; optv = mod_choice_name(m); }
            thumb = icon_of(m->meta.id, m->meta.icon);
            if (i < 64 && g_mod_prev[i].ok) pv = &g_mod_prev[i];
        } else if (g_tab == TAB_STORE && g_store_state == 1 && i < n) {
            const StoreEntry *e = &g_store.e[i];
            title = e->name;
            snprintf(metabuf, sizeof metabuf, "by %s  -  v%s  -  %lu KB", e->author, e->version, (unsigned long)(e->size + 1023) / 1024);
            meta = metabuf;
            desc = e->desc;
            tags = e->tags;
            int m = find_mod(e->id);
            if (m < 0) { status = "NOT INSTALLED"; stc = COL_ACCENT; filled = 0; }
            else if (version_cmp(g_mods.items[m].meta.version, e->version) < 0) { status = "UPDATE"; stc = COL_BRASS; }
            else { status = "INSTALLED"; stc = COL_GOOD; }
            thumb = icon_of(e->id, e->icon);
            if (i < 64 && g_store_prev[i].ok) pv = &g_store_prev[i];
        } else if (g_tab == TAB_TOOLS) {
            title = TOOL_NAMES[i];
            tool = i;
            if (i == T_ABOUT) {
                snprintf(descbuf, sizeof descbuf, "%s  %s%s", TOOL_HINTS[i], game_status(),
                         envIsHomebrew() ? "  Running from the Homebrew Launcher (.3dsx): updates install the HOME menu version." : "");
                desc = descbuf;
            } else desc = TOOL_HINTS[i];
        } else {
            title = g_tab == TAB_MODS ? "Welcome aboard" : "Community store";
            desc = g_tab == TAB_MODS ? "Install mods from the Store tab, switch them on here, then press START to apply them." : "Browse mods made by the community.";
        }
        float de = ease_out_cubic(clampf(g_detail_t / 0.4f, 0, 1)), da = ease_out_cubic(clampf((g_detail_t - 0.1f) / 0.4f, 0, 1));

        /* the monitor: the mod's picture, or its submarine on the sonar */
        monitor_frame(8, 32, 202, 106);
        if (pv) gx_preview_draw(pv, 13, 37, 192, 96, de);
        else {
            draw_sonar(13, 37, 192, 96, t);
            if (tool >= 0) {
                draw_gear(109, 85, 22, col_alpha(COL_BRASS, 0.85f), t * 0.6f);
                tool_icon(tool, 109, 85, 1.0f, t * 2.0f);
            } else if (thumb >= 0) {
                float sx = 49 + (1.0f - de) * 50.0f, sy = 70 + sinf(t * 1.6f) * 2.0f;
                gx_img(SH_ICONS, IC_SUB(thumb), sx, sy, 120, 41, de, false);
                stern_bubbles(sx, 120, sy, 41, t, de, 9);
            } else {
                gx_img(SH_ICONS, IC_LOGO, 29, 50, 160, 67, 1.0f, false);
            }
        }
        monitor_glass(8, 32, 202, 106);

        /* the facts, right of the monitor */
        gx_text_fit(220 + (1.0f - de) * 20.0f, 32, 172, 0.62f, col_alpha(COL_TEXT, de), TX_LEFT, title);
        gx_rect(220, 58, 172.0f * de, 2, col_alpha(COL_ACCENT, 0.8f));
        gx_text_fit(220, 63, 172, 0.38f, col_alpha(COL_DIM, da), TX_LEFT, meta);
        float cx = 220;
        if (status[0]) cx += chip(cx, 82, status, stc, filled, da) + 4;
        if (tags[0]) {
            char tg[96];
            snprintf(tg, sizeof tg, "%s", tags);
            char *comma = strchr(tg, ',');
            if (comma) *comma = 0;
            if (cx + gx_text_w(tg, 0.36f) + 12 < 392) chip(cx, 82, tg, COL_DIM, 0, da);
        }
        if (optn[0]) {
            panel(220, 102, 172, 36, 7, da);
            gx_text_fit(228, 104, 100, 0.34f, col_alpha(COL_DIM, da), TX_LEFT, optn);
            gx_text_fit(228, 117, 130, 0.48f, col_alpha(COL_ACCENT, da), TX_LEFT, optv);
            gx_rrect(370, 112, 16, 16, 8, col_alpha(RGBA(182, 116, 255, 230), da));
            gx_text(378, 113, 0.36f, col_alpha(C_INK, da), TX_CENTER, "Y");
        } else if (tool >= 0) {
            float wx = chip(220, 82, "A  run", COL_ACCENT, 1, da);
            if (tool == T_APPLY || tool == T_ALLOFF) chip(224 + wx, 82, g_dirty ? "changes waiting" : "overlay up to date", g_dirty ? COL_BRASS : COL_GOOD, 0, da);
            else if (tool == T_UPDATE) chip(224 + wx, 82, "v" APP_VERSION, COL_DIM, 0, da);
            else if (tool == T_ABOUT) chip(224 + wx, 82, g_game ? (game_source() == 2 ? "game: SD folder" : "game: installed") : "game not found", g_game ? COL_GOOD : COL_BAD, 0, da);
        } else if (g_tab == TAB_MODS && i < n && g_mods.items[i].valid) {
            char fb[80];
            snprintf(fb, sizeof fb, "%d file(s) - %d patch(es)", g_mods.items[i].n_files, g_mods.items[i].n_patches);
            gx_text_fit(220, 108, 172, 0.38f, col_alpha(COL_DIM, da), TX_LEFT, fb);
        }

        /* the description */
        panel(8, 144, 384, 66, 8, 1.0f);
        char lines[5][96];
        int nl = wrap_text(desc, 0.41f, 366, lines, 4);
        for (int k = 0; k < nl; k++) {
            float la = ease_out_cubic(clampf((g_detail_t - 0.15f - (float)k * 0.05f) / 0.35f, 0, 1));
            gx_text(17, 148 + k * 14.5f, 0.41f, col_alpha(COL_TEXT, la), TX_LEFT, lines[k]);
        }
    }

    /* footer with key badges */
    gx_grad_v(0, 214, SCR_TW, 26, RGBA(24, 10, 52, 170), RGBA(12, 4, 30, 245));
    gx_rect(0, 214, SCR_TW, 1, RGBA(160, 118, 240, 140));
    draw_hints();

    /* "mods applied" celebration: a burst of bubbles and a stamp */
    if (g_celebrate > 0) {
        float p = 1.6f - g_celebrate;                    /* 0 .. 1.6 s */
        for (int k = 0; k < 30; k++) {
            float spread = ((float)((k * 37) % 30) / 29.0f - 0.5f) * 2.0f;
            float sp = 60.0f + (float)((k * 53) % 40);
            float bx = 200 + spread * 100.0f * p + sinf(p * 6.0f + k) * 4.0f;
            float by = 214 - sp * p;
            float ba = clampf(1.0f - p / 1.6f, 0, 1);
            gx_circle(bx, by, 2.0f + (float)(k % 3), RGBA(220, 200, 255, (u8)(170 * ba)));
        }
        float s = ease_out_back(clampf(p / 0.35f, 0, 1));
        float fa = clampf(g_celebrate / 0.4f, 0, 1);
        gx_shadow_rrect(200 - 120 * s, 120 - 22 * s, 240 * s, 44 * s, 12, 5);
        gx_rrect_grad(200 - 120 * s, 120 - 22 * s, 240 * s, 44 * s, 12, col_alpha(RGBA(30, 90, 60, 245), fa), col_alpha(RGBA(14, 44, 30, 245), fa));
        gx_rrect_outline(200 - 120 * s, 120 - 22 * s, 240 * s, 44 * s, 12, col_alpha(COL_GOOD, fa));
        gx_text(200, 120 - 15 * s, 0.72f * s, col_alpha(COL_GOOD, fa), TX_CENTER, "MODS APPLIED");
    }

    if (toast.t > 0) {
        float in = ease_out_back(toast.in), out = toast.t < 0.4f ? toast.t / 0.4f : 1.0f;
        float w = 364, h = 28, x = (SCR_TW - w) / 2, ty = 214 - 6 - h * in + (1.0f - out) * 20;
        gx_shadow_rrect(x, ty, w, h, 9, 4);
        gx_rrect_grad(x, ty, w, h, 9, col_alpha(RGBA(40, 20, 80, 252), out), col_alpha(RGBA(16, 6, 36, 252), out));
        gx_rrect_outline(x, ty, w, h, 9, col_alpha(toast.color, 0.7f * out));
        gx_circle(x + 14, ty + h / 2, 4, col_alpha(toast.color, out));
        gx_text_fit(x + 26, ty + 6, w - 36, 0.46f, col_alpha(COL_TEXT, out), TX_LEFT, toast.text);
    }
}

/* ---- the chooser grid on the bottom screen ---- */
#define GRID_Y     34
#define GRID_COLS  4
#define TILE_W     74
#define TILE_H     56
#define TILE_PY    60
#define GRID_VIEW  174

static void opt_tile_pos(int idx, float *x, float *y) {
    *x = 6 + (float)(idx % GRID_COLS) * (TILE_W + 4);
    *y = GRID_Y + (float)(idx / GRID_COLS) * TILE_PY - g_opt_scroll;
}

static void draw_chooser(float a, float slide) {
    const ModItem *mi = &g_mods.items[g_opt_mod];
    const ModOption *po = &mi->meta.opt[g_opt_o];
    float t = (float)gx_time();
    gx_rect(0, 0, SCR_BW, SCR_H, RGBA(8, 3, 22, (u8)(252 * a)));
    /* header */
    gx_grad_v(0, slide, SCR_BW, 30, col_alpha(RGBA(20, 8, 46, 255), a), col_alpha(RGBA(36, 16, 74, 255), a));
    gx_rect(0, 29 + slide, SCR_BW, 1, col_alpha(RGBA(160, 118, 240, 140), a));
    gx_text_fit(10, 6 + slide, 200, 0.5f, col_alpha(COL_TEXT, a), TX_LEFT, po->name);
    if (mi->meta.nopt > 1) gx_text(316, 8 + slide, 0.36f, col_alpha(COL_DIM, a), TX_RIGHT, "L R: other option");
    else {
        char cnt[24];
        snprintf(cnt, sizeof cnt, "%d to choose from", po->nch);
        gx_text(312, 8 + slide, 0.38f, col_alpha(COL_DIM, a), TX_RIGHT, cnt);
    }
    /* tiles */
    for (int idx = 0; idx < po->nch; idx++) {
        float x, y;
        opt_tile_pos(idx, &x, &y);
        y += slide;
        if (y + TILE_H < GRID_Y - 2 || y > GRID_Y + GRID_VIEW) continue;
        float ta = a * clampf(1.0f - fmaxf(0.0f, (GRID_Y - 2) - y) / 20.0f, 0, 1) * clampf(1.0f - fmaxf(0.0f, y + TILE_H - (GRID_Y + GRID_VIEW + 2)) / 20.0f, 0, 1);
        int sel = idx == g_opt_row, cur = idx == mi->sel[g_opt_o];
        if (sel) gx_rrect(x - 3, y - 3, TILE_W + 6, TILE_H + 6, 10, col_alpha(COL_ACCENT, (0.35f + 0.12f * sinf(t * 4.0f)) * ta));
        gx_rrect_grad(x, y, TILE_W, TILE_H, 8, col_alpha(sel ? RGBA(84, 46, 150, 250) : RGBA(44, 22, 86, 240), ta), col_alpha(sel ? RGBA(46, 22, 92, 250) : RGBA(24, 10, 52, 240), ta));
        gx_rrect_outline(x, y, TILE_W, TILE_H, 8, col_alpha(sel ? COL_ACCENT : RGBA(160, 118, 240, 80), ta));
        const GxPreview *th = idx < MOD_MAX_CH ? &g_opt_thumb[idx] : NULL;
        float ps = sel ? 38 + sinf(t * 5.0f) * 1.0f : 34;
        if (th && th->ok) gx_preview_draw(th, x + TILE_W / 2 - ps / 2, y + 22 - ps / 2, ps, ps, ta);
        else gx_text(x + TILE_W / 2, y + 12, 0.5f, col_alpha(COL_DIM, ta), TX_CENTER, po->ch[idx].empty ? "-" : "?");
        gx_text_fit(x + TILE_W / 2, y + 40, TILE_W - 6, 0.34f, col_alpha(sel ? COL_TEXT : COL_DIM, ta), TX_CENTER, po->ch[idx].name);
        if (cur) { gx_circle(x + TILE_W - 9, y + 9, 6, col_alpha(COL_GOOD, ta)); gx_line(x + TILE_W - 12, y + 9, x + TILE_W - 9.5f, y + 11.5f, 1.6f, col_alpha(C_INK, ta)); gx_line(x + TILE_W - 9.5f, y + 11.5f, x + TILE_W - 5.5f, y + 6, 1.6f, col_alpha(C_INK, ta)); }
        if (po->ch[idx].remote && idx < MOD_MAX_CH && !g_opt_cached[idx]) { gx_circle(x + 9, y + 9, 6, col_alpha(COL_BRASS, ta)); gx_tri(x + 5.5f, y + 7, x + 12.5f, y + 7, x + 9, y + 12, col_alpha(C_INK, ta)); }
        if (po->ch[idx].game[0]) gx_rrect(x + 4, y + 4, 4, 4, 2, col_alpha(COL_BRASS, ta));
    }
    /* scroll bar */
    int rows = (po->nch + GRID_COLS - 1) / GRID_COLS;
    float total = (float)rows * TILE_PY;
    if (total > GRID_VIEW) {
        float bh = GRID_VIEW * GRID_VIEW / total, by = GRID_Y + (GRID_VIEW - bh) * clampf(g_opt_scroll / (total - GRID_VIEW), 0, 1);
        gx_rrect(315, GRID_Y + slide, 3, GRID_VIEW, 1, col_alpha(RGBA(255, 255, 255, 20), a));
        gx_rrect(315, by + slide, 3, bh, 1, col_alpha(COL_ACCENT, a));
    }
    /* buttons */
    gx_grad_v(0, 208 + slide, SCR_BW, 32, col_alpha(RGBA(20, 8, 46, 245), a), col_alpha(RGBA(10, 4, 26, 255), a));
    gx_rect(0, 208 + slide, SCR_BW, 1, col_alpha(RGBA(160, 118, 240, 140), a));
    gx_rrect(8, 213 + slide, 92, 22, 11, col_alpha(RGBA(96, 76, 140, 255), a));
    gx_text(54, 216 + slide, 0.44f, col_alpha(C_INK, a), TX_CENTER, "B  Back");
    if (po->on_hull) {
        gx_rrect(114, 213 + slide, 92, 22, 11, col_alpha(RGBA(70, 48, 116, 255), a));
        gx_text(160, 216 + slide, 0.4f, col_alpha(COL_TEXT, a), TX_CENTER, "Y  Other sub");
    }
    gx_rrect_grad(220, 213 + slide, 92, 22, 11, col_alpha(RGBA(206, 150, 255, 255), a), col_alpha(RGBA(140, 84, 230, 255), a));
    gx_text(266, 216 + slide, 0.44f, col_alpha(C_INK, a), TX_CENTER, "A  Choose");
}

static void draw_modal(void) {
    if (M.kind == M_NONE) return;
    float t = clampf(M.t, 0, 1);
    float slide = (1.0f - ease_out_back(t)) * 30.0f;
    if (M.kind == M_OPTIONS) { draw_chooser(t, slide); return; }
    gx_rect(0, 0, SCR_BW, SCR_H, RGBA(0, 0, 10, (u8)(170 * t)));
    if (M.kind == M_PROGRESS) {
        float py = 62 + slide;
        gx_rrect(14, py, 292, 116, 12, RGBA(24, 10, 52, 255));
        panel(14, py, 292, 116, 12, 1.0f);
        gx_text_fit(28, py + 10, 264, 0.56f, COL_TEXT, TX_LEFT, M.title);
        gx_text_fit(28, py + 34, 264, 0.42f, COL_DIM, TX_LEFT, M.detail);
        /* the bar fills from the right: the submarine leads it bow first */
        float f = clampf(M.frac, 0, 1), bx = 28, bw = 264, by = py + 82;
        float fill = 8 + (bw - 8) * f;
        gx_rrect(bx, by, bw, 14, 7, RGBA(8, 3, 20, 255));
        gx_rrect_grad(bx + bw - fill, by, fill, 14, 7, RGBA(210, 150, 255, 255), RGBA(130, 76, 220, 255));
        float sx = bx + bw - fill - 8, sy = by - 22 + sinf((float)gx_time() * 6.0f) * 1.5f;
        gx_img(SH_ICONS, IC_SUB(M.sub), sx, sy, 52, 18, 1.0f, false);
        stern_bubbles(sx, 52, sy, 18, (float)gx_time() * 2.0f, 1.0f, 3);
        char pc[16];
        snprintf(pc, sizeof pc, "%d%%", (int)(f * 100.0f + 0.5f));
        gx_text(bx + bw, by - 16, 0.4f, COL_ACCENT, TX_RIGHT, pc);
        gx_text(160, py + 100, 0.36f, COL_DIM, TX_CENTER, "B cancels a download");
        return;
    }
    float py = 26 + slide, ph = 188;
    gx_rrect(12, py, 296, ph, 12, RGBA(24, 10, 52, 255));
    panel(12, py, 296, ph, 12, 1.0f);
    u32 tc = M.kind == M_MESSAGE ? COL_BAD : COL_BRASS;
    if (M.kind == M_MESSAGE && (strstr(M.title, "Updated") || strstr(M.title, "date"))) tc = COL_GOOD;
    gx_rrect(12, py, 296, 30, 12, col_alpha(tc, 0.16f));
    gx_rect(12, py + 18, 296, 12, col_alpha(tc, 0.16f));
    gx_circle(30, py + 15, 7, col_alpha(tc, 0.9f));
    gx_text(30, py + 7, 0.44f, C_INK, TX_CENTER, M.kind == M_MESSAGE ? "!" : "?");
    gx_text_fit(44, py + 6, 254, 0.56f, tc, TX_LEFT, M.title);
    char lines[9][96];
    int n = wrap_text(M.msg, 0.43f, 268, lines, 8);
    for (int i = 0; i < n; i++) gx_text(26, py + 38 + i * 15, 0.43f, COL_TEXT, TX_LEFT, lines[i]);
    if (M.kind == M_CONFIRM) {
        gx_rrect(24, 174 + slide, 128, 30, 15, RGBA(96, 76, 140, 255));
        gx_text(88, 180 + slide, 0.48f, C_INK, TX_CENTER, "B  No");
        gx_rrect_grad(168, 174 + slide, 128, 30, 15, RGBA(206, 150, 255, 255), RGBA(140, 84, 230, 255));
        gx_text(232, 180 + slide, 0.48f, C_INK, TX_CENTER, "A  Yes");
    } else {
        gx_rrect_grad(96, 174 + slide, 128, 30, 15, RGBA(206, 150, 255, 255), RGBA(140, 84, 230, 255));
        gx_text(160, 180 + slide, 0.48f, C_INK, TX_CENTER, "A  OK");
    }
}

static void render(void) {
    gx_begin();
    gx_target_top();
    draw_top();
    gx_target_bottom();
    draw_bottom();
    draw_modal();
    gx_end();
}

static void splash(const char *msg) {
    gx_begin();
    gx_bg_update(gx_dt());
    gx_target_top();
    gx_bg_draw(SCR_TW, SCR_H, 0);
    gx_img(SH_ICONS, IC_LOGO, 60, 40, 280, 117, 1.0f, false);
    gx_text(SCR_TW / 2, 172, 0.5f, COL_DIM, TX_CENTER, msg);
    gx_target_bottom();
    gx_bg_draw(SCR_BW, SCR_H, 0);
    gx_end();
}

/* ------------------------------------------------------------------ run */

int app_run(void) {
    if (!gx_init()) {
        gfxInitDefault();
        consoleInit(GFX_TOP, NULL);
        printf("Graphics init failed.\nPress START to exit.\n");
        while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gfxFlushBuffers(); gfxSwapBuffers(); gspWaitForVBlank(); }
        gfxExit();
        return 1;
    }
    hidSetRepeatParameters(18, 4);
    fsInit();
    romfsInit();                                   /* our own romfs: the CA bundle */
    splash("Reading the game files...");
    splash("Reading the game files...");
    net_init();
    g_game = game_open();
    snprintf(g_overlay, sizeof g_overlay, "sdmc:/luma/titles/%s/romfs", game_title_hex());
    mgr_set_title(game_title_hex());
    fsu_mkdirs(MODS_DIR);
    mgr_set_download_dir(BASE "/downloads");
    reload_mods();
    if (!g_game) open_message("Game files not found", game_status());
    pend(PA_UPDCHECK_QUIET, 0, 0);

    while (aptMainLoop() && !g_quit) {
        hidScanInput();
        gx_begin();
        update(gx_dt());
        gx_target_top();
        draw_top();
        gx_target_bottom();
        draw_bottom();
        draw_modal();
        gx_end();
        run_pending();
    }

    game_close(g_game);
    net_exit();
    romfsExit();
    mgr_free(&g_mods);
    store_free(&g_store);
    gx_exit();
    return 0;
}
