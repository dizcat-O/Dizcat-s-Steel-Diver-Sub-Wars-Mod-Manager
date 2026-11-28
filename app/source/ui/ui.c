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
#include "../device/cia.h"
#include "../device/net.h"

#define BASE      "sdmc:/3ds/SDSWModManager"
#define MODS_DIR  BASE "/mods"
#define STATE     BASE "/state.json"
#define OVERLAY   "sdmc:/luma/titles/" TITLE_ID "/romfs"

#define TAB_H     30
#define ROW_H     38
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
    "Delete EVERYTHING in luma/titles/" TITLE_ID "/romfs, also files that were not put there by this app.",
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
static GxPreview g_opt_thumb[MOD_MAX_CH];
static int g_opt_cached[MOD_MAX_CH];                /* remote choices already on the SD card */
static int g_dl_mod, g_dl_o, g_dl_row;                /* the remote choice being fetched after the chooser closed */

static const uint8_t HULL_ANCHOR[36][2] = {
    {126, 145}, {129, 133}, {128, 139}, {124, 145}, {124, 145}, {126, 139},
    {124, 139}, {128, 139}, {124, 145}, {124, 145}, {124, 139}, {126, 139},
    {124, 139}, {126, 139}, {124, 133}, {126, 145}, {126, 145}, {129, 139},
    {128, 145}, {128, 151}, {128, 139}, {126, 145}, {120, 128}, {122, 139},
    {133, 133}, {129, 145}, {128, 139}, {126, 145}, {128, 133}, {128, 133},
    {128, 133}, {128, 133}, {126, 122}, {128, 133}, {126, 128}, {126, 133}
};

static void opt_free(void) { for (int i = 0; i < MOD_MAX_CH; i++) gx_preview_free(&g_opt_thumb[i]); }

static void opt_load(int mi, int o) {
    opt_free();
    const ModItem *it = &g_mods.items[mi];
    const ModOption *po = &it->meta.opt[o];
    ModSrc *s = modsrc_open(it->path);
    if (!s) return;
    for (int c = 0; c < po->nch; c++) {
        char name[200];
        uint8_t *b; size_t n;
        snprintf(name, sizeof name, "options/%s/%s/thumb.t3x", po->id, po->ch[c].id);
        if (s->read(s->ctx, name, &b, &n) == 0) { gx_pic_load(&g_opt_thumb[c], b, n); free(b); }
    }
    modsrc_close(s);
    for (int c = 0; c < po->nch && c < MOD_MAX_CH; c++) g_opt_cached[c] = po->ch[c].remote ? mgr_remote_cached(&it->meta, o, c) : 1;
    g_opt_o = o;
    g_opt_row = it->sel[o] >= 0 && it->sel[o] < po->nch ? it->sel[o] : 0;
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

    if (M.kind != M_NONE) {
        float target = M.closing ? 0.0f : 1.0f;
        M.t = approach(M.t, target, dt, 16.0f);
        if (M.closing && M.t < 0.03f) { if (M.kind == M_OPTIONS) opt_free(); M.kind = M_NONE; M.closing = 0; }
        if (M.kind == M_CONFIRM && !M.closing) {
            int yes = (kd & KEY_A) != 0, no = (kd & KEY_B) != 0;
            if (kd & KEY_TOUCH) {
                if (tp.px >= 170 && tp.px < 294 && tp.py >= 164 && tp.py < 198) yes = 1;
                if (tp.px >= 26 && tp.px < 150 && tp.py >= 164 && tp.py < 198) no = 1;
            }
            if (yes) { M.closing = 1; pend(PA_CONFIRMED, M.act, M.arg); }
            else if (no) M.closing = 1;
        } else if (M.kind == M_MESSAGE && !M.closing) {
            if ((kd & (KEY_A | KEY_B | KEY_START)) || (kd & KEY_TOUCH)) M.closing = 1;
        } else if (M.kind == M_OPTIONS && !M.closing) {
            ModItem *mi = &g_mods.items[g_opt_mod];
            const ModOption *po = &mi->meta.opt[g_opt_o];
            if ((kr & KEY_DOWN) && g_opt_row + 1 < po->nch) g_opt_row++;
            if ((kr & KEY_UP) && g_opt_row > 0) g_opt_row--;
            if ((kd & KEY_RIGHT) && g_opt_o + 1 < mi->meta.nopt) opt_load(g_opt_mod, g_opt_o + 1);
            if ((kd & KEY_LEFT) && g_opt_o > 0) opt_load(g_opt_mod, g_opt_o - 1);
            if (kd & KEY_Y) g_opt_sub = (g_opt_sub + 1 + (int)(svcGetSystemTick() % 34)) % 36;
            int ok = (kd & KEY_A) != 0;
            if (kd & KEY_TOUCH) {
                int first = g_opt_row > 2 ? g_opt_row - 2 : 0;
                if (first > po->nch - 6) first = po->nch > 6 ? po->nch - 6 : 0;
                if (tp.px >= 24 && tp.px < 152 && tp.py >= 60 && tp.py < 60 + 6 * 22) {
                    int r = first + (tp.py - 60) / 22;
                    if (r < po->nch) { if (r == g_opt_row) ok = 1; g_opt_row = r; }
                }
                if (tp.px >= 160 && tp.px < 296 && tp.py >= 60 && tp.py < 172) g_opt_sub = (g_opt_sub + 1 + (int)(svcGetSystemTick() % 34)) % 36;
                if (tp.py >= 164 && tp.px >= 170 && tp.px < 294) ok = 1;
                if (tp.py >= 164 && tp.px >= 26 && tp.px < 150) M.closing = 1;
            }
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

static void chip(float x, float y, float w, const char *s, u32 bg, float a) {
    gx_rrect(x, y, w, 18, 5, col_alpha(bg, a));
    gx_text(x + w / 2, y + 2, 0.4f, col_alpha(RGBA(20, 6, 40, 255), a), TX_CENTER, s);
}

static void draw_toggle(float x, float y, float k, float a) {
    gx_rrect(x, y, 44, 22, 11, col_alpha(col_mix(RGBA(70, 52, 104, 255), COL_ACCENT, k), a));
    gx_circle(x + 11 + 22 * k, y + 11 + 1, 8.5f, col_alpha(RGBA(0, 0, 0, 60), a));
    gx_circle(x + 11 + 22 * k, y + 11, 8.5f, col_alpha(RGBA(245, 240, 255, 255), a));
}

static void draw_gear(float cx, float cy, float r, u32 c, float spin) {
    gx_circle(cx, cy, r * 0.72f, c);
    for (int k = 0; k < 8; k++) {
        float an = (float)k * 0.785398f + spin;
        gx_circle(cx + cosf(an) * r, cy + sinf(an) * r, r * 0.26f, c);
    }
    gx_circle(cx, cy, r * 0.32f, RGBA(34, 16, 70, 255));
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

static float row_alpha(int tab, int i) {
    float e = clampf((g_enter_t[tab] - (float)i * 0.035f) / 0.22f, 0, 1);
    return ease_out_cubic(e);
}

static void draw_row_panel(float x, float y, float w, float h, float a) {
    gx_shadow_rrect(x, y, w, h, 7, 3);
    gx_rrect(x, y, w, h, 7, col_alpha(COL_PANEL, a));
    gx_rect(x + 7, y + 1, w - 14, 1, col_alpha(RGBA(255, 255, 255, 26), a));      /* top sheen */
}

static void draw_row_content(int tab, int i, float x, float y, float w, float h, float a, int selected) {
    char sub[160];
    float t = (float)gx_time();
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
        float bob = selected ? sinf(t * 2.4f) * 1.5f : 0.0f;
        const GxPreview *pv = (tab == TAB_MODS ? (i < 64 ? &g_mod_prev[i] : NULL) : (i < 64 ? &g_store_prev[i] : NULL));
        if (pv && pv->ok) {
            gx_rrect(x + 6, y + 2, 60, 30, 4, col_alpha(COL_EDGE, a));
            gx_preview_draw(pv, x + 8, y + 3, 56, 28, dim ? a * 0.45f : a);
        } else {
            gx_rrect(x + 6, y + 5, 62, h - 10, 5, col_alpha(RGBA(14, 6, 32, 200), a));
            gx_img(SH_ICONS, IC_SUB(icon), x + 9, y + (h - 19) / 2 + bob, 56, 19, a, dim);
            if (selected && !dim) stern_bubbles(x + 9, 56, y + (h - 19) / 2 + bob, 19, t, a * 0.8f, i);
        }
        snprintf(sub, sizeof sub, "v%s  by %s", version, author);
        if (tab == TAB_MODS) {
            const ModItem *m = &g_mods.items[i];
            gx_text_fit(x + 76, y + 3, 150, 0.5f, col_alpha(m->valid ? COL_TEXT : COL_BAD, a), TX_LEFT, name);
            gx_text_fit(x + 76, y + 19, 156, 0.38f, col_alpha(COL_DIM, a), TX_LEFT, m->valid ? sub : m->problem);
            if (m->valid) draw_toggle(x + w - 54, y + 6, i < 256 ? g_knob[i] : (float)m->enabled, a);
            else chip(x + w - 54, y + 8, 44, "ERROR", COL_BAD, a);
        } else {
            const StoreEntry *e = &g_store.e[i];
            gx_text_fit(x + 76, y + 3, 150, 0.5f, col_alpha(COL_TEXT, a), TX_LEFT, name);
            gx_text_fit(x + 76, y + 19, 156, 0.38f, col_alpha(COL_DIM, a), TX_LEFT, sub);
            int m = find_mod(e->id);
            if (m < 0) chip(x + w - 66, y + 8, 56, "GET", COL_ACCENT, a);
            else if (version_cmp(g_mods.items[m].meta.version, e->version) < 0) chip(x + w - 66, y + 8, 56, "UPDATE", col_mix(COL_BRASS, RGBA(255, 240, 200, 255), 0.3f + 0.3f * sinf(t * 4.0f)), a);
            else chip(x + w - 66, y + 8, 56, "INSTALLED", COL_GOOD, a);
        }
    } else {
        u32 c = i == T_RESET ? COL_BAD : COL_BRASS;
        draw_gear(x + 24, y + h / 2, 7, col_alpha(c, 0.9f * a), selected ? t * 1.6f : 0.0f);
        gx_text_fit(x + 44, y + 9, 228, 0.52f, col_alpha(c, a), TX_LEFT, TOOL_NAMES[i]);
        float nudge = selected ? sinf(t * 5.0f) * 2.0f + 2.0f : 0.0f;
        gx_tri(x + w - 16 + nudge, y + 11, x + w - 16 + nudge, y + 23, x + w - 8 + nudge, y + 17, col_alpha(COL_DIM, a));
    }
}

static void draw_list(int tab, float xoff, float alpha, int active) {
    int n = item_count(tab);
    float base = LIST_Y - g_scroll[tab];
    float x = 8 + xoff, w = 304, h = ROW_H - 4;
    if (tab == TAB_STORE && g_store_state != 1) {
        gx_img(SH_ICONS, IC_CREW(6), SCR_BW / 2 - 20 + xoff, 66, 40, 40, alpha, false);
        gx_text(SCR_BW / 2 + xoff, 112, 0.5f, col_alpha(COL_TEXT, alpha), TX_CENTER, g_store_state == 2 ? "The store could not be reached." : "Press A to load the store.");
        if (g_store_state == 2) gx_text_fit(SCR_BW / 2 + xoff, 132, 280, 0.4f, col_alpha(COL_BAD, alpha), TX_CENTER, g_store_err);
        return;
    }
    if (n == 0) {
        float t = (float)gx_time();
        gx_img(SH_ICONS, IC_SUB(((int)(t / 4.0f)) % 36), SCR_BW / 2 - 32 + xoff, 64 + sinf(t * 2.0f) * 3.0f, 64, 22, alpha * 0.8f, false);
        gx_text(SCR_BW / 2 + xoff, 98, 0.5f, col_alpha(COL_TEXT, alpha), TX_CENTER, tab == TAB_MODS ? "No mods on board yet." : "The store is empty.");
        if (tab == TAB_MODS) {
            gx_text(SCR_BW / 2 + xoff, 122, 0.42f, col_alpha(COL_DIM, alpha), TX_CENTER, "Open the Store tab (R), or put .sdmod files in");
            gx_text(SCR_BW / 2 + xoff, 138, 0.42f, col_alpha(COL_DIM, alpha), TX_CENTER, "sdmc:/3ds/SDSWModManager/mods/");
        }
        return;
    }
    /* 1. panels */
    for (int i = 0; i < n; i++) {
        float y = base + i * ROW_H;
        if (y > SCR_H || y + ROW_H < TAB_H) continue;
        float ra = alpha * row_alpha(tab, i);
        draw_row_panel(x + (1.0f - ra) * 24.0f, y, w, h, ra);
    }
    /* 2. the selection glides from row to row */
    if (active && g_sel[tab] < n) {
        float y = base + g_selpos[tab];
        float glow = 0.16f + 0.25f * g_press + 0.05f * sinf((float)gx_time() * 3.0f);
        gx_rrect(x - 2, y - 2, w + 4, h + 4, 9, col_alpha(COL_ACCENT, glow * 0.45f * alpha));
        gx_rrect(x, y, w, h, 7, col_alpha(COL_ACCENT, glow * alpha));
        gx_rrect_outline(x, y, w, h, 7, col_alpha(COL_ACCENT, alpha));
        gx_rect(x + 1, y + 7, 3, h - 14, col_alpha(COL_ACCENT, alpha));
    }
    /* 3. content */
    for (int i = 0; i < n; i++) {
        float y = base + i * ROW_H;
        if (y > SCR_H || y + ROW_H < TAB_H) continue;
        float ra = alpha * row_alpha(tab, i);
        draw_row_content(tab, i, x + (1.0f - ra) * 24.0f, y, w, h, ra, active && i == g_sel[tab]);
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
    /* tab bar */
    float t = (float)gx_time();
    gx_grad_v(0, 0, SCR_BW, TAB_H, RGBA(24, 10, 52, 252), RGBA(38, 18, 76, 248));
    gx_rect(0, TAB_H - 1, SCR_BW, 1, COL_EDGE);
    float tw = SCR_BW / (float)NTABS;
    gx_rrect(g_tabx + 6, 3, tw - 12, TAB_H - 7, 7, RGBA(182, 116, 255, 40));
    for (int k = 0; k < NTABS; k++) {
        float cx = tw * k + tw / 2;
        int on = k == g_tab;
        u32 c = on ? COL_TEXT : COL_DIM;
        float a = on ? 1.0f : 0.55f;
        float bob = on ? sinf(t * 3.0f) * 1.5f : 0.0f;
        if (k == TAB_MODS) gx_img(SH_ICONS, IC_SUB(4), cx - 44, 9 + bob, 30, 10, a, false);
        else if (k == TAB_STORE) gx_img(SH_ICONS, IC_CREW(6), cx - 37, 4 + bob, 20, 20, a, false);
        else draw_gear(cx - 28, 14 + bob, 6.5f, col_alpha(COL_BRASS, a), on ? t * 1.2f : 0.0f);
        gx_text(cx + 10, 6, 0.52f, c, TX_CENTER, TAB_NAMES[k]);
    }
    gx_rect(g_tabx + 16, TAB_H - 3, tw - 32, 3, COL_ACCENT);
}

/* sonar screen behind the selected submarine */
static void draw_sonar(float x, float y, float w, float h, float t) {
    float cx = x + w / 2, cy = y + h / 2;
    gx_rrect(x, y, w, h, 8, RGBA(10, 4, 26, 230));
    for (int k = 1; k < 4; k++) gx_rect(x + 6, y + h * k / 4.0f, w - 12, 1, RGBA(182, 116, 255, 26));
    for (int k = 1; k < 6; k++) gx_rect(x + w * k / 6.0f, y + 5, 1, h - 10, RGBA(182, 116, 255, 22));
    float rx = w / 2 - 8, ry = h / 2 - 6;
    float ang = t * 1.8f;
    for (int k = 0; k < 7; k++) {                       /* sweep with a fading trail */
        float an = ang - (float)k * 0.09f;
        gx_line(cx, cy, cx + cosf(an) * rx, cy + sinf(an) * ry, 1.5f, RGBA(182, 116, 255, (u8)(120 - k * 16)));
    }
    float r = fmodf(t * 0.6f, 1.0f);                    /* ping ring */
    for (int k = 0; k < 28; k++) {
        float an = (float)k * 6.2832f / 28.0f;
        gx_circle(cx + cosf(an) * rx * r, cy + sinf(an) * ry * r, 1.0f, RGBA(220, 190, 255, (u8)(150 * (1.0f - r))));
    }
    gx_rrect_outline(x, y, w, h, 8, COL_EDGE);
}

static void hint_key(float *x, float y, const char *key, const char *label, int draw) {
    float kw = gx_text_w(key, 0.38f) + 10;
    if (kw < 16) kw = 16;
    if (draw) {
        gx_rrect(*x, y, kw, 16, 8, RGBA(182, 116, 255, 220));
        gx_text(*x + kw / 2, y + 1, 0.38f, RGBA(20, 6, 40, 255), TX_CENTER, key);
        gx_text(*x + kw + 4, y + 1, 0.42f, COL_DIM, TX_LEFT, label);
    }
    *x += kw + 4 + gx_text_w(label, 0.42f) + 12;
}

static void draw_hints(void) {
    static const char *mods[][2] = { { "A", "on / off" }, { "X", "remove" }, { "START", "apply" }, { "L R", "tabs" } };
    static const char *store[][2] = { { "A", "install" }, { "START", "apply" }, { "L R", "tabs" }, { "B", "quit" } };
    static const char *tools[][2] = { { "A", "run" }, { "L R", "tabs" }, { "B", "quit" } };
    static const char *mods_opt[][2] = { { "A", "on / off" }, { "Y", "options" }, { "START", "apply" }, { "X", "remove" } };
    const char *(*h)[2] = g_tab == TAB_MODS ? mods : g_tab == TAB_STORE ? store : tools;
    if (g_tab == TAB_MODS && g_sel[TAB_MODS] < g_mods.n && g_mods.items[g_sel[TAB_MODS]].valid && g_mods.items[g_sel[TAB_MODS]].meta.nopt) h = mods_opt;
    int n = g_tab == TAB_TOOLS ? 3 : 4;
    float w = 0;
    for (int i = 0; i < n; i++) hint_key(&w, 0, h[i][0], h[i][1], 0);
    float x = (SCR_TW - (w - 12)) / 2;
    for (int i = 0; i < n; i++) hint_key(&x, 220, h[i][0], h[i][1], 1);
}

static void draw_top(void) {
    float t = (float)gx_time();
    gx_bg_draw(SCR_TW, SCR_H, 0);

    /* ambient: submarines cruising bow first at three depths, behind everything */
    static const struct { float speed, y, w, a, phase; } lane[2] = { { 7, 38, 34, 0.32f, 0 }, { 13, 66, 52, 0.5f, 260 } };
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

    /* header */
    gx_grad_v(0, 0, SCR_TW, 26, RGBA(24, 10, 52, 245), RGBA(38, 18, 76, 215));
    gx_rect(0, 25, SCR_TW, 1, COL_EDGE);
    gx_text(10, 4, 0.52f, COL_ACCENT, TX_LEFT, "DIZCAT'S SDSW MOD MANAGER");
    const char *st; u32 sc; float lamp = 0.6f + 0.4f * sinf(t * 3.0f);
    if (g_dirty) { st = "NOT APPLIED"; sc = COL_BRASS; lamp = 0.5f + 0.5f * sinf(t * 7.0f); }
    else if (g_game) { st = game_source() == 2 ? "READY*" : "READY"; sc = COL_GOOD; }
    else { st = "GAME NOT FOUND"; sc = COL_BAD; }
    float sw = gx_text_w(st, 0.5f);
    float lx = SCR_TW - 14 - sw - 12;
    gx_circle(lx, 13, 7.0f, col_alpha(sc, 0.25f * lamp));
    gx_circle(lx, 13, 4.0f, col_alpha(sc, 0.6f + 0.4f * lamp));
    gx_text(lx + 10, 4, 0.5f, sc, TX_LEFT, st);

    /* what is selected */
    int i = g_sel[g_tab], n = item_count(g_tab);
    const char *title = "", *meta = "", *desc = "", *extra = "";
    char metabuf[160] = "", extrabuf[200] = "", descbuf[420] = "";
    u32 extracol = COL_DIM;
    int thumb = -1;
    const GxPreview *topprev = NULL;
    if (g_tab == TAB_MODS && i < n && i < 64 && g_mod_prev[i].ok) topprev = &g_mod_prev[i];
    if (g_tab == TAB_STORE && g_store_state == 1 && i < n && i < 64 && g_store_prev[i].ok) topprev = &g_store_prev[i];
    if (g_tab == TAB_MODS && i < n) {
        const ModItem *m = &g_mods.items[i];
        title = m->meta.name;
        snprintf(metabuf, sizeof metabuf, "v%s  -  by %s", m->meta.version, m->meta.author);
        meta = metabuf;
        desc = m->valid ? m->meta.desc : "";
        if (m->valid) snprintf(extrabuf, sizeof extrabuf, "%d replacement file(s), %d patch file(s)   %s", m->n_files, m->n_patches, m->enabled ? "ENABLED" : "disabled");
        else { snprintf(extrabuf, sizeof extrabuf, "Problem: %s", m->problem); extracol = COL_BAD; }
        if (m->valid && m->meta.nopt) {
            const ModOption *po = &m->meta.opt[0];
            snprintf(extrabuf, sizeof extrabuf, "Y: %s = %s   %s", po->name, po->ch[m->sel[0] >= 0 && m->sel[0] < po->nch ? m->sel[0] : 0].name, m->enabled ? "ENABLED" : "disabled");
            extracol = COL_ACCENT;
        }
        extra = extrabuf;
        thumb = icon_of(m->meta.id, m->meta.icon);
    } else if (g_tab == TAB_STORE && g_store_state == 1 && i < n) {
        const StoreEntry *e = &g_store.e[i];
        title = e->name;
        snprintf(metabuf, sizeof metabuf, "v%s  -  by %s", e->version, e->author);
        meta = metabuf;
        desc = e->desc;
        snprintf(extrabuf, sizeof extrabuf, "%s%s%lu bytes", e->tags, e->tags[0] ? "   -   " : "", (unsigned long)e->size);
        extra = extrabuf;
        thumb = icon_of(e->id, e->icon);
    } else if (g_tab == TAB_TOOLS) {
        title = TOOL_NAMES[i];
        if (i == T_ABOUT) { snprintf(descbuf, sizeof descbuf, "%s  %s", TOOL_HINTS[i], game_status()); desc = descbuf; }
        else desc = TOOL_HINTS[i];
    } else {
        title = g_tab == TAB_MODS ? "Welcome aboard" : "Community store";
        desc = g_tab == TAB_MODS ? "Install mods from the Store tab, switch them on here, then press START to apply them." : "Browse mods made by the community.";
    }

    /* logo + sonar with the selected submarine diving in from the right, bow first */
    gx_img(SH_ICONS, IC_LOGO, 8, 30 + sinf(t * 1.1f) * 1.5f, 150, 63, 1.0f, false);
    float de = ease_out_cubic(clampf(g_detail_t / 0.45f, 0, 1));
    draw_sonar(262, 30, 130, 64, t);
    if (topprev) {
        gx_preview_draw(topprev, 267, 32, 120, 60, de);
        gx_rrect_outline(262, 30, 130, 64, 8, col_alpha(COL_ACCENT, 0.9f * de));
    } else if (thumb >= 0) {
        float sx = 277 + (1.0f - de) * 70.0f, sy = 44 + sinf(t * 1.6f) * 2.0f;
        gx_img(SH_ICONS, IC_SUB(thumb), sx, sy, 100, 34, de, false);
        stern_bubbles(sx, 100, sy, 34, t, de, 9);
    } else {
        gx_img(SH_ICONS, IC_CREW(((int)(t / 2.5f)) % 40), 303, 38, 48, 48, 1.0f, false);
    }

    /* detail panel: title slides in, the rest fades after it */
    float y = 98;
    gx_shadow_rrect(8, y, 384, 112, 8, 4);
    gx_rrect(8, y, 384, 112, 8, RGBA(20, 8, 44, 215));
    gx_rect(16, y + 1, 368, 1, RGBA(255, 255, 255, 24));
    float ta = de, da = ease_out_cubic(clampf((g_detail_t - 0.12f) / 0.4f, 0, 1));
    gx_text_fit(20 + (1.0f - ta) * 30.0f, y + 4, 360, 0.64f, col_alpha(COL_TEXT, ta), TX_LEFT, title);
    gx_rect(20, y + 30, 360.0f * ta, 2, col_alpha(COL_ACCENT, 0.75f));
    gx_text_fit(20, y + 34, 360, 0.44f, col_alpha(COL_ACCENT, da), TX_LEFT, meta);
    char lines[5][96];
    int maxl = extra[0] ? 3 : 4;
    int nl = wrap_text(desc, 0.43f, 356, lines, maxl);
    for (int k = 0; k < nl; k++) {
        float la = ease_out_cubic(clampf((g_detail_t - 0.18f - (float)k * 0.05f) / 0.35f, 0, 1));
        gx_text(20, y + (meta[0] ? 50 : 38) + k * 14, 0.43f, col_alpha(COL_TEXT, la), TX_LEFT, lines[k]);
    }
    if (extra[0]) {
        gx_rect(20, y + 93, 356, 1, col_alpha(RGBA(182, 116, 255, 60), da));
        gx_text_fit(20, y + 96, 360, 0.4f, col_alpha(extracol, da), TX_LEFT, extra);
    }

    /* footer with key badges */
    gx_grad_v(0, 214, SCR_TW, 26, RGBA(24, 10, 52, 190), RGBA(14, 6, 32, 245));
    gx_rect(0, 214, SCR_TW, 1, COL_EDGE);
    draw_hints();

    /* "mods applied" celebration: a burst of bubbles and a stamp */
    if (g_celebrate > 0) {
        float p = 1.6f - g_celebrate;                    /* 0 .. 1.6 s */
        for (int k = 0; k < 26; k++) {
            float spread = ((float)((k * 37) % 26) / 25.0f - 0.5f) * 2.0f;
            float sp = 60.0f + (float)((k * 53) % 40);
            float bx = 200 + spread * 90.0f * p + sinf(p * 6.0f + k) * 4.0f;
            float by = 214 - sp * p;
            float ba = clampf(1.0f - p / 1.6f, 0, 1);
            gx_circle(bx, by, 2.0f + (float)(k % 3), RGBA(220, 200, 255, (u8)(170 * ba)));
        }
        float s = ease_out_back(clampf(p / 0.35f, 0, 1));
        float fa = clampf(g_celebrate / 0.4f, 0, 1);
        gx_rrect(200 - 110 * s, 150 - 20 * s, 220 * s, 40 * s, 10, col_alpha(RGBA(20, 60, 40, 235), fa));
        gx_rrect_outline(200 - 110 * s, 150 - 20 * s, 220 * s, 40 * s, 10, col_alpha(COL_GOOD, fa));
        gx_text(200, 150 - 13 * s, 0.7f * s, col_alpha(COL_GOOD, fa), TX_CENTER, "MODS APPLIED");
    }

    if (toast.t > 0) {
        float in = ease_out_back(toast.in), out = toast.t < 0.4f ? toast.t / 0.4f : 1.0f;
        float w = 360, h = 28, x = (SCR_TW - w) / 2, ty = 214 - 6 - h * in + (1.0f - out) * 20;
        gx_shadow_rrect(x, ty, w, h, 8, 4);
        gx_rrect(x, ty, w, h, 8, col_alpha(RGBA(14, 6, 32, 250), out));
        gx_rrect(x, ty, 5, h, 3, col_alpha(toast.color, out));
        gx_text_fit(x + 16, ty + 6, w - 28, 0.48f, col_alpha(COL_TEXT, out), TX_LEFT, toast.text);
    }
}

static void draw_modal(void) {
    if (M.kind == M_NONE) return;
    float t = clampf(M.t, 0, 1);
    gx_rect(0, 0, SCR_BW, SCR_H, RGBA(0, 0, 10, (u8)(170 * t)));
    float slide = (1.0f - ease_out_back(t)) * 36.0f;
    float py = 22 + slide, ph = 196;
    gx_shadow_rrect(12, py, 296, ph, 10, 6);
    gx_rrect(12, py, 296, ph, 10, RGBA(34, 16, 70, 255));
    gx_rect(22, py + 1, 276, 1, RGBA(255, 255, 255, 30));
    gx_rrect_outline(12, py, 296, ph, 10, COL_EDGE);
    gx_text_fit(26, py + 8, 268, 0.6f, M.kind == M_MESSAGE ? COL_BAD : COL_BRASS, TX_LEFT, M.title);
    if (M.kind == M_CONFIRM || M.kind == M_MESSAGE) {
        char lines[9][96];
        int n = wrap_text(M.msg, 0.44f, 268, lines, 9);
        for (int i = 0; i < n; i++) gx_text(26, py + 36 + i * 15, 0.44f, COL_TEXT, TX_LEFT, lines[i]);
    }
    if (M.kind == M_CONFIRM) {
        gx_rrect(26, 164 + slide, 124, 34, 6, RGBA(110, 88, 150, 255));
        gx_text(88, 172 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "No (B)");
        gx_rrect(170, 164 + slide, 124, 34, 6, COL_ACCENT);
        gx_text(232, 172 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "Yes (A)");
    } else if (M.kind == M_OPTIONS) {
        const ModItem *mi = &g_mods.items[g_opt_mod];
        const ModOption *po = &mi->meta.opt[g_opt_o];
        int first = g_opt_row > 2 ? g_opt_row - 2 : 0;
        if (first > po->nch - 6) first = po->nch > 6 ? po->nch - 6 : 0;
        gx_text_fit(26, py + 30, 126, 0.42f, COL_DIM, TX_LEFT, po->name);
        for (int r = 0; r < 6 && first + r < po->nch; r++) {
            int idx = first + r;
            float ry = py + 38 + (float)r * 22;
            if (idx == g_opt_row) gx_rrect(24, ry, 128, 20, 5, COL_ACCENT);
            int dl = po->ch[idx].remote && idx < MOD_MAX_CH && !g_opt_cached[idx];
            gx_text_fit(30, ry + 3, dl ? 84 : 108, 0.46f, idx == g_opt_row ? RGBA(20, 6, 40, 255) : COL_TEXT, TX_LEFT, po->ch[idx].name);
            if (dl) gx_text(116, ry + 6, 0.34f, idx == g_opt_row ? RGBA(20, 6, 40, 255) : COL_BRASS, TX_LEFT, "download");
            if (idx == mi->sel[g_opt_o]) gx_circle(143, ry + 10, 3, idx == g_opt_row ? RGBA(20, 6, 40, 255) : COL_GOOD);
        }
        gx_rrect(160, py + 38, 136, 118, 8, RGBA(14, 6, 32, 255));
        float sx = 166, sy = py + 46;
        gx_img(SH_ICONS, IC_SUB(g_opt_sub), sx, sy, 124, 43, 1.0f, false);
        if (g_opt_row < MOD_MAX_CH && po->on_hull) {
            float hx = sx + (float)HULL_ANCHOR[g_opt_sub][0] / 255.0f * 124.0f, hy = sy + (float)HULL_ANCHOR[g_opt_sub][1] / 255.0f * 43.0f;
            gx_preview_draw(&g_opt_thumb[g_opt_row], hx - 8, hy - 8, 16, 16, 1.0f);
        }
        gx_rect(170, py + 96, 116, 1, RGBA(255, 255, 255, 30));
        if (g_opt_row < MOD_MAX_CH) gx_preview_draw(&g_opt_thumb[g_opt_row], 202, py + 102, 48, 48, 1.0f);
        gx_text(228, py + 160, 0.38f, COL_DIM, TX_CENTER, "Y / tap: other submarine");
        gx_rrect(26, 164 + slide, 124, 34, 6, RGBA(110, 88, 150, 255));
        gx_text(88, 172 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "Cancel (B)");
        gx_rrect(170, 164 + slide, 124, 34, 6, COL_ACCENT);
        gx_text(232, 172 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "Choose (A)");
    } else if (M.kind == M_MESSAGE) {
        gx_rrect(96, 188 + slide, 128, 34, 6, COL_ACCENT);
        gx_text(160, 196 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "OK (A)");
    } else {
        gx_text_fit(26, py + 40, 268, 0.46f, COL_TEXT, TX_LEFT, M.detail);
        /* the bar fills from the right: the submarine leads it bow first */
        float f = clampf(M.frac, 0, 1), bx = 28, bw = 264, by = py + 118;
        float fill = 6 + (bw - 6) * f;
        gx_rrect(bx, by, bw, 16, 8, RGBA(14, 6, 32, 255));
        gx_rrect(bx + bw - fill, by, fill, 16, 8, COL_ACCENT);
        float sx = bx + bw - fill - 6, sy = by - 24 + sinf((float)gx_time() * 6.0f) * 2.0f;
        gx_img(SH_ICONS, IC_SUB(M.sub), sx, sy, 56, 19, 1.0f, false);
        stern_bubbles(sx, 56, sy, 19, (float)gx_time() * 2.0f, 1.0f, 3);
        gx_text(160, py + 146, 0.4f, COL_DIM, TX_CENTER, "B cancels a download");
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
