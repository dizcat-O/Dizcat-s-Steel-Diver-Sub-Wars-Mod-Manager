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
enum { T_APPLY = 0, T_ALLOFF, T_REFRESH, T_RESET, T_ABOUT, NTOOLS };
static const char *const TOOL_NAMES[NTOOLS] = { "Apply mods now", "Turn all mods off", "Refresh the store", "Reset the overlay folder", "Game files and about" };
static const char *const TOOL_HINTS[NTOOLS] = {
    "Rebuild the Luma romfs overlay from the enabled mods. Needed after every change (START does the same).",
    "Disable every mod and remove their files from the overlay: the game is back to normal.",
    "Download the community store list again.",
    "Delete EVERYTHING in luma/titles/" TITLE_ID "/romfs, also files that were not put there by this app.",
    "Dizcat's SDSW Mod Manager v1.1, GPL-3.0. Mods are applied with Luma3DS LayeredFS to the romfs of Steel Diver: Sub Wars.",
};

/* ------------------------------------------------------------------ state */

static ModList g_mods;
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

enum { M_NONE = 0, M_CONFIRM, M_PROGRESS, M_MESSAGE };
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

enum { A_NONE = 0, A_REMOVE_MOD, A_RESET_OVERLAY, A_QUIT };

/* blocking work (network, applying) must not run inside a frame: input only records what to do afterwards */
enum { PA_NONE = 0, PA_PRIMARY, PA_APPLY, PA_FETCH, PA_CONFIRMED };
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
    mgr_free(&g_mods);
    mgr_scan(MODS_DIR, STATE, &g_mods);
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
    if (rc == 0) { g_dirty = 0; say(COL_GOOD, "Applied: %d file(s) in the overlay. Start the game.", written); }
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

static void fetch_store(void) {
    open_progress("Contacting the store");
    uint8_t *buf; size_t len;
    char err[160] = "";
    store_free(&g_store);
    if (net_get(STORE_INDEX_URL, &buf, &len, 1024 * 1024, net_cb, NULL, err, sizeof err) != 0) {
        g_store_state = 2;
        snprintf(g_store_err, sizeof g_store_err, "%s", err);
        close_progress();
        open_message("The store could not be reached", err);
        return;
    }
    if (store_parse((const char *)buf, len, &g_store, err, sizeof err) != 0) {
        g_store_state = 2;
        snprintf(g_store_err, sizeof g_store_err, "%s", err);
        close_progress();
        open_message("The store list is not valid", err);
    } else {
        g_store_state = 1;
        g_sel[TAB_STORE] = 0;
        close_progress();
        say(COL_GOOD, "%d mod(s) in the store", g_store.n);
    }
    free(buf);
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
    ModMeta meta;
    int ok = s && mgr_validate(s, g_game, err, sizeof err) == 0 && mgr_read_meta(s, &meta, err, sizeof err) == 0;
    if (ok && strcmp(meta.id, e->id) != 0) { snprintf(err, sizeof err, "the package id does not match the store entry"); ok = 0; }
    modsrc_close(s);
    close_progress();
    if (!ok) { fsu_remove(path); open_message("The mod was refused", err); return; }
    reload_mods();
    int m = find_mod(e->id);
    if (m >= 0) { g_mods.items[m].enabled = 1; g_dirty = 1; }
    say(COL_GOOD, "Installed %s. Press START to apply.", e->name);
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
    g_tab = (t + NTABS) % NTABS;
    if (g_tab == TAB_STORE && g_store_state == 0) pend(PA_FETCH, 0, 0);
}

static void tap(int x, int y) {
    if (y < TAB_H) { switch_tab(x * NTABS / SCR_BW); return; }
    int i = (int)((y - LIST_Y + g_scroll[g_tab]) / ROW_H);
    if (i < 0 || i >= item_count(g_tab)) return;
    if (i == g_sel[g_tab]) pend(PA_PRIMARY, 0, 0);
    else g_sel[g_tab] = i;
}

static void update(float dt) {
    u32 kd = hidKeysDown(), kr = hidKeysDownRepeat(), kh = hidKeysHeld(), ku = hidKeysUp();
    touchPosition tp;
    hidTouchRead(&tp);
    gx_bg_update(dt);
    if (toast.t > 0) { toast.t -= dt; toast.in = clampf(toast.in + dt / 0.3f, 0, 1); }
    g_tabx = approach(g_tabx, (float)g_tab * (SCR_BW / (float)NTABS), dt, 18.0f);
    for (int t = 0; t < NTABS; t++) {
        g_scroll[t] = approach(g_scroll[t], g_scroll_t[t], dt, 18.0f);
        g_selpos[t] = approach(g_selpos[t], (float)g_sel[t] * ROW_H, dt, 22.0f);
    }

    if (M.kind != M_NONE) {
        float target = M.closing ? 0.0f : 1.0f;
        M.t = approach(M.t, target, dt, 16.0f);
        if (M.closing && M.t < 0.03f) { M.kind = M_NONE; M.closing = 0; }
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
        }
        return;
    }

    int n = item_count(g_tab);
    if (kd & KEY_R) switch_tab(g_tab + 1);
    if (kd & KEY_L) switch_tab(g_tab - 1);
    if ((kr & KEY_DOWN) && g_sel[g_tab] + 1 < n) { g_sel[g_tab]++; keep_visible(); }
    if ((kr & KEY_UP) && g_sel[g_tab] > 0) { g_sel[g_tab]--; keep_visible(); }
    if (kd & KEY_A) pend(PA_PRIMARY, 0, 0);
    if ((kd & KEY_X) && g_tab == TAB_MODS && g_sel[TAB_MODS] < g_mods.n) {
        open_confirm("Remove mod", "Delete this mod's package from the SD card? (the overlay changes after the next apply)", A_REMOVE_MOD, g_sel[TAB_MODS]);
    }
    if ((kd & (KEY_Y | KEY_START))) pend(PA_APPLY, 0, 0);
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

static void chip(float x, float y, float w, const char *s, u32 bg) {
    gx_rrect(x, y, w, 18, 5, bg);
    gx_text(x + w / 2, y + 2, 0.4f, RGBA(20, 6, 40, 255), TX_CENTER, s);
}

static void draw_toggle(float x, float y, int on) {
    gx_rrect(x, y, 44, 22, 11, on ? COL_ACCENT : RGBA(70, 52, 104, 255));
    gx_circle(x + (on ? 33 : 11), y + 11, 8.5f, RGBA(245, 240, 255, 255));
}

static void draw_gear(float cx, float cy, float r, u32 c) {
    gx_circle(cx, cy, r * 0.72f, c);
    for (int k = 0; k < 8; k++) {
        float a = (float)k * 0.785398f + (float)gx_time() * 0.5f;
        gx_circle(cx + cosf(a) * r, cy + sinf(a) * r, r * 0.26f, c);
    }
    gx_circle(cx, cy, r * 0.32f, RGBA(34, 16, 70, 255));
}

static void draw_row(int tab, int i, float y, int selected) {
    float x = 8, w = 304, h = ROW_H - 4;
    gx_shadow_rrect(x, y, w, h, 6, 3);
    gx_rrect(x, y, w, h, 6, selected ? COL_PANEL2 : COL_PANEL);
    if (selected) { gx_rrect_outline(x, y, w, h, 6, COL_ACCENT); gx_rect(x + 1, y + 6, 3, h - 12, COL_ACCENT); }
    char sub[160];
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
        gx_img(SH_ICONS, IC_SUB(icon), x + 8, y + (h - 19) / 2, 56, 19, 1.0f, dim);
        if (tab == TAB_MODS) {
            const ModItem *m = &g_mods.items[i];
            gx_text_fit(x + 72, y + 3, 150, 0.5f, m->valid ? COL_TEXT : COL_BAD, TX_LEFT, name);
            snprintf(sub, sizeof sub, "v%s  by %s", version, author);
            gx_text_fit(x + 72, y + 19, 160, 0.38f, COL_DIM, TX_LEFT, m->valid ? sub : m->problem);
            if (m->valid) draw_toggle(x + w - 54, y + 6, m->enabled);
            else chip(x + w - 54, y + 8, 44, "ERROR", COL_BAD);
        } else {
            const StoreEntry *e = &g_store.e[i];
            gx_text_fit(x + 72, y + 3, 150, 0.5f, COL_TEXT, TX_LEFT, name);
            snprintf(sub, sizeof sub, "v%s  by %s", version, author);
            gx_text_fit(x + 72, y + 19, 160, 0.38f, COL_DIM, TX_LEFT, sub);
            int m = find_mod(e->id);
            if (m < 0) chip(x + w - 66, y + 8, 56, "GET", COL_ACCENT);
            else if (version_cmp(g_mods.items[m].meta.version, e->version) < 0) chip(x + w - 66, y + 8, 56, "UPDATE", COL_BRASS);
            else chip(x + w - 66, y + 8, 56, "INSTALLED", COL_GOOD);
        }
    } else {
        u32 c = i == T_RESET ? COL_BAD : COL_BRASS;
        draw_gear(x + 22, y + h / 2, 7, col_alpha(c, 0.9f));
        gx_text_fit(x + 42, y + 9, 230, 0.52f, c, TX_LEFT, TOOL_NAMES[i]);
        gx_tri(x + w - 14, y + 11, x + w - 14, y + 23, x + w - 6, y + 17, COL_DIM);
    }
}

static void draw_bottom(void) {
    gx_bg_draw(SCR_BW, SCR_H, g_scroll[g_tab] * 0.4f);
    int n = item_count(g_tab);
    float base = LIST_Y - g_scroll[g_tab];
    if (g_tab == TAB_STORE && g_store_state != 1) {
        gx_text(SCR_BW / 2, 90, 0.5f, COL_TEXT, TX_CENTER, g_store_state == 2 ? "The store could not be reached." : "Press A to load the store.");
        if (g_store_state == 2) gx_text_fit(SCR_BW / 2, 112, 280, 0.4f, COL_BAD, TX_CENTER, g_store_err);
    } else if (n == 0) {
        gx_text(SCR_BW / 2, 80, 0.5f, COL_TEXT, TX_CENTER, g_tab == TAB_MODS ? "No mods installed yet." : "The store is empty.");
        if (g_tab == TAB_MODS) {
            gx_text(SCR_BW / 2, 104, 0.42f, COL_DIM, TX_CENTER, "Open the Store tab (R), or put .sdmod files in");
            gx_text(SCR_BW / 2, 120, 0.42f, COL_DIM, TX_CENTER, "sdmc:/3ds/SDSWModManager/mods/");
        }
    } else {
        for (int i = 0; i < n; i++) {
            float y = base + i * ROW_H;
            if (y > SCR_H || y + ROW_H < TAB_H) continue;
            draw_row(g_tab, i, y, i == g_sel[g_tab]);
        }
    }
    /* tab bar */
    gx_grad_v(0, 0, SCR_BW, TAB_H, RGBA(24, 10, 52, 252), RGBA(34, 16, 70, 245));
    gx_rect(0, TAB_H - 1, SCR_BW, 1, COL_EDGE);
    float tw = SCR_BW / (float)NTABS;
    for (int t = 0; t < NTABS; t++) {
        float cx = tw * t + tw / 2;
        u32 c = t == g_tab ? COL_TEXT : COL_DIM;
        float a = t == g_tab ? 1.0f : 0.6f;
        if (t == TAB_MODS) gx_img(SH_ICONS, IC_SUB(4), cx - 42, 9, 30, 10, a, false);
        else if (t == TAB_STORE) gx_img(SH_ICONS, IC_CREW(6), cx - 36, 4, 20, 20, a, false);
        else draw_gear(cx - 27, 15, 7, col_alpha(COL_BRASS, a));
        gx_text(cx + 10, 6, 0.52f, c, TX_CENTER, TAB_NAMES[t]);
    }
    gx_rect(g_tabx + 14, TAB_H - 3, tw - 28, 3, COL_ACCENT);
}

static void draw_top(void) {
    float t = (float)gx_time();
    gx_bg_draw(SCR_TW, SCR_H, 0);
    gx_grad_v(0, 0, SCR_TW, 26, RGBA(24, 10, 52, 240), RGBA(34, 16, 70, 200));
    gx_rect(0, 25, SCR_TW, 1, COL_EDGE);
    gx_text(10, 4, 0.52f, COL_ACCENT, TX_LEFT, "DIZCAT'S SDSW MOD MANAGER");
    if (g_dirty) {
        float p = 0.5f + 0.5f * sinf(t * 5.0f);
        gx_circle(290, 13, 4, col_alpha(COL_BRASS, 0.5f + 0.5f * p));
        gx_text(298, 4, 0.5f, COL_BRASS, TX_LEFT, "NOT APPLIED");
    } else if (g_game) {
        gx_circle(318, 13, 4, COL_GOOD);
        gx_text(326, 4, 0.5f, COL_GOOD, TX_LEFT, game_source() == 2 ? "READY*" : "READY");
    } else {
        gx_circle(284, 13, 4, COL_BAD);
        gx_text(292, 4, 0.5f, COL_BAD, TX_LEFT, "GAME NOT FOUND");
    }

    int i = g_sel[g_tab], n = item_count(g_tab);
    const char *title = "", *meta = "", *desc = "", *extra = "";
    char metabuf[160] = "", extrabuf[200] = "", descbuf[420] = "";
    u32 extracol = COL_DIM;
    int thumb = -1;
    if (g_tab == TAB_MODS && i < n) {
        const ModItem *m = &g_mods.items[i];
        title = m->meta.name;
        snprintf(metabuf, sizeof metabuf, "v%s  -  by %s", m->meta.version, m->meta.author);
        meta = metabuf;
        desc = m->valid ? m->meta.desc : "";
        if (m->valid) snprintf(extrabuf, sizeof extrabuf, "%d replacement file(s), %d patch file(s)   %s", m->n_files, m->n_patches, m->enabled ? "ENABLED" : "disabled");
        else { snprintf(extrabuf, sizeof extrabuf, "Problem: %s", m->problem); extracol = COL_BAD; }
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

    /* band: logo, a submarine cruising, and the selected mod's submarine */
    gx_img(SH_ICONS, IC_LOGO, 8, 30 + sinf(t * 1.1f) * 1.5f, 150, 63, 1.0f, false);
    {
        int k = ((int)(t / 9.0f)) % 36;
        float x = fmodf(t * 16.0f, 150.0f) + 150.0f;
        gx_img(SH_ICONS, IC_SUB(k), x - 40, 60 + sinf(t * 1.7f) * 4.0f, 64, 22, 0.55f, false);
    }
    gx_rrect(262, 30, 130, 64, 8, RGBA(20, 8, 44, 205));
    gx_rrect_outline(262, 30, 130, 64, 8, COL_EDGE);
    if (thumb >= 0) gx_img(SH_ICONS, IC_SUB(thumb), 270, 44 + sinf(t * 1.6f) * 2.0f, 114, 39, 1.0f, false);
    else gx_img(SH_ICONS, IC_CREW(((int)(t / 2.0f)) % 40), 301, 42, 48, 48, 1.0f, false);

    /* detail panel */
    float y = 100;
    gx_rrect(8, y, 384, 108, 8, RGBA(20, 8, 44, 205));
    gx_text_fit(20, y + 4, 360, 0.64f, COL_TEXT, TX_LEFT, title);
    gx_rect(20, y + 30, 360, 2, col_alpha(COL_ACCENT, 0.7f));
    gx_text_fit(20, y + 35, 360, 0.44f, COL_ACCENT, TX_LEFT, meta);
    char lines[5][96];
    int nl = wrap_text(desc, 0.44f, 356, lines, 4);
    for (int k = 0; k < nl; k++) gx_text(20, y + 52 + k * 14, 0.44f, COL_TEXT, TX_LEFT, lines[k]);
    gx_text_fit(20, y + 90, 360, 0.4f, extracol, TX_LEFT, extra);

    gx_grad_v(0, 214, SCR_TW, 26, RGBA(24, 10, 52, 180), RGBA(14, 6, 32, 240));
    gx_rect(0, 214, SCR_TW, 1, COL_EDGE);
    const char *hint = g_tab == TAB_MODS ? "A: on/off    X: remove    START: apply    L/R: tabs    B: quit"
                     : g_tab == TAB_STORE ? "A: install / update    START: apply    L/R: tabs    B: quit"
                                          : "A: run    L/R: tabs    B: quit";
    gx_text(SCR_TW / 2, 219, 0.44f, COL_DIM, TX_CENTER, hint);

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
    } else if (M.kind == M_MESSAGE) {
        gx_rrect(96, 188 + slide, 128, 34, 6, COL_ACCENT);
        gx_text(160, 196 + slide, 0.52f, RGBA(20, 6, 40, 255), TX_CENTER, "OK (A)");
    } else {
        gx_text_fit(26, py + 40, 268, 0.46f, COL_TEXT, TX_LEFT, M.detail);
        float f = clampf(M.frac, 0, 1), bx = 28, bw = 264, by = py + 118;
        gx_rrect(bx, by, bw, 16, 8, RGBA(14, 6, 32, 255));
        gx_rrect(bx, by, 6 + (bw - 6) * f, 16, 8, COL_ACCENT);
        /* a submarine of the game rides the progress bar */
        gx_img(SH_ICONS, IC_SUB(M.sub), bx + (bw - 56) * f, by - 24 + sinf((float)gx_time() * 6.0f) * 2.0f, 56, 19, 1.0f, false);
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
    reload_mods();
    if (!g_game) open_message("Game files not found", game_status());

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
