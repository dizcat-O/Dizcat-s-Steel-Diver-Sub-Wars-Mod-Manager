/* Mod manager core: mod sources (folder / .sdmod), the game's own files, validation, build into the Luma overlay. */
#ifndef MANAGER_H
#define MANAGER_H

#include <stddef.h>
#include <stdint.h>

#define TITLE_ID "00040000000D7E00"      /* the European release: the default and what mods list */
void mgr_set_title(const char *hex16);       /* the installed game, whatever its region (mods listing TITLE_ID are accepted for it) */
const char *mgr_title(void);

/* ---- where a mod's files come from ---- */
typedef struct ModSrc {
    int (*read)(void *ctx, const char *name, uint8_t **buf, size_t *len);          /* 0 on success */
    int (*list)(void *ctx, const char *prefix, char ***names, int *n);             /* sorted, names starting with prefix */
    void (*close)(void *ctx);
    void *ctx;
} ModSrc;

ModSrc *modsrc_open(const char *path);          /* folder, or .sdmod when built with the zip backend */
ModSrc *modsrc_open_dir(const char *dir);
ModSrc *modsrc_open_zip(const char *file);      /* zip backend, device builds only */
void modsrc_close(ModSrc *s);
void names_free(char **names, int n);

/* ---- the game's own files (update romfs first, then base game) ---- */
typedef struct GameFs {
    int (*read)(void *ctx, const char *rel, uint8_t **buf, size_t *len);
    int (*glob)(void *ctx, const char *pattern, char ***rels, int *n);
    void *ctx;
} GameFs;

GameFs *gamefs_open_dirs(const char *const *roots, int nroots);
void gamefs_close(GameFs *g);

/* ---- mods ---- */
/* options of a mod (docs/MOD_FORMAT.md): the user picks one choice per option, its files options/<opt>/<choice>/romfs/ are added */
#define MOD_MAX_OPT 3
#define MOD_MAX_CH 48
/* a choice brings files (options/<opt>/<choice>/romfs/), nothing ("empty": the game's own files), one file downloaded on demand
   ("remote"), or one of the game's own emblem textures ("game": "textures/decal_30.bxml", needs the option's "emblem" block) */
typedef struct {
    char id[24], name[40];
    int empty, remote;
    char game[64];
    char rpath[120], rurl[240], rsha[72];         /* remote: romfs path to write, https url, sha256 */
    uint32_t rsize;
} ModChoice;
typedef struct {
    char id[24], name[40];
    int nch, on_hull;                             /* on_hull: the chooser draws the picture on a submarine */
    char em_left[64], em_right[64], em_tpl[64];   /* "emblem": where a game emblem's two halves go, and the game texture they are shaped like */
    ModChoice ch[MOD_MAX_CH];
} ModOption;
typedef struct { char id[64], name[96], version[24], author[64], desc[480]; int icon; int nopt; ModOption opt[MOD_MAX_OPT]; } ModMeta;       /* icon: game sub icon 0..35, -1 = pick from the id */

typedef struct {
    ModMeta meta;
    char path[300];
    int enabled;
    int sel[MOD_MAX_OPT];        /* chosen choice of each option */
    int valid;
    char problem[120];
    int n_files, n_patches;
} ModItem;

typedef struct { ModItem *items; int n, cap; } ModList;

int mgr_read_meta(ModSrc *s, ModMeta *m, char *err, size_t errsz);
/* downloaded remote choices live in <dir>/<mod>_<option>_<choice>_<hash>.bin; the app sets the folder once */
void mgr_set_download_dir(const char *dir);
void mgr_remote_cache_path(const ModMeta *m, int opt, int choice, char *out, size_t n);
int mgr_remote_cached(const ModMeta *m, int opt, int choice);          /* 1 = present with the right size */
int mgr_validate(ModSrc *s, GameFs *g, char *err, size_t errsz);      /* g != NULL: patches are dry-run against the game files */

/* mods folder + state file -> list (valid or not), enabled flags and order restored from the state */
int mgr_scan(const char *mods_dir, const char *state_path, ModList *out);
void mgr_free(ModList *l);

typedef void (*MgrProgress)(void *ctx, const char *what, int done, int total);

/* rebuild the overlay: remove what the previous run wrote, build every enabled mod in order, save the state */
int mgr_apply(const ModList *l, GameFs *g, const char *overlay_root, const char *state_path, MgrProgress cb, void *ctx,
              char *err, size_t errsz, int *files_written);
int mgr_save_state(const char *state_path, const ModList *l, const char *const *files, const char *const *owners, int nfiles);

/* files written by the last apply (for conflict display); filled by mgr_scan from the state */
extern char **g_state_files, **g_state_owners;
extern int g_state_nfiles;

#endif
