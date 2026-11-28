#include "net.h"
#include "../core/urlcheck.h"
#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/fsutil.h"
#define GAME_DIR "sdmc:/3ds/SDSWModManager/game"

static u32 *s_soc;
static int s_net_ok;
static CURL *s_curl;                       /* one handle for every request: the HTTPS connection is kept alive */

int net_init(void) {
    s_soc = (u32 *)memalign(0x1000, 0x100000);
    if (!s_soc) return -1;
    if (R_FAILED(socInit(s_soc, 0x100000))) { free(s_soc); s_soc = NULL; return -2; }
    if (curl_global_init(CURL_GLOBAL_ALL) != 0) { socExit(); free(s_soc); s_soc = NULL; return -3; }
    s_net_ok = 1;
    return 0;
}

void net_exit(void) {
    if (!s_net_ok) return;
    if (s_curl) { curl_easy_cleanup(s_curl); s_curl = NULL; }
    curl_global_cleanup();
    socExit();
    free(s_soc);
    s_soc = NULL;
    s_net_ok = 0;
}

typedef struct { uint8_t *d; size_t n, cap, max; int overflow; } Acc;

static size_t on_data(char *p, size_t sz, size_t nm, void *u) {
    Acc *a = (Acc *)u;
    size_t n = sz * nm;
    if (a->n + n > a->max) { a->overflow = 1; return 0; }
    if (a->n + n + 1 > a->cap) {
        size_t nc = a->cap ? a->cap * 2 : 16384;
        while (nc < a->n + n + 1) nc *= 2;
        uint8_t *nd = (uint8_t *)realloc(a->d, nc);
        if (!nd) return 0;
        a->d = nd; a->cap = nc;
    }
    memcpy(a->d + a->n, p, n);
    a->n += n;
    a->d[a->n] = 0;
    return n;
}

typedef struct { NetProgress cb; void *ctx; } Prog;

static int on_progress(void *u, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal; (void)ulnow;
    Prog *p = (Prog *)u;
    return p->cb ? p->cb(p->ctx, (double)dlnow, (double)dltotal) : 0;
}

int net_get(const char *url, uint8_t **buf, size_t *len, size_t max_len, NetProgress cb, void *ctx, char *err, size_t errsz) {
    if (!s_net_ok) { snprintf(err, errsz, "network not available"); return -1; }
    int lan = url_is_lan_http(url);
    if (!lan && !url_allowed(url, 0)) { snprintf(err, errsz, "only https (or http on your own network) is allowed"); return -1; }
    if (!s_curl) s_curl = curl_easy_init();
    CURL *c = s_curl;
    if (!c) { snprintf(err, errsz, "curl init failed"); return -2; }
    curl_easy_reset(c);                                                 /* keeps the open connection */
    Acc acc = { NULL, 0, 0, max_len, 0 };
    Prog pr = { cb, ctx };
    char cerr[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "SDSWModManager/1.0");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 120L);
    curl_easy_setopt(c, CURLOPT_CAINFO, "romfs:/cacert.pem");           /* certificates are verified */
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, lan ? (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS) : (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, cerr);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &acc);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &pr);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    if (rc != CURLE_OK) {
        free(acc.d);
        if (acc.overflow) snprintf(err, errsz, "download too big");
        else if (rc == CURLE_ABORTED_BY_CALLBACK) snprintf(err, errsz, "cancelled");
        else snprintf(err, errsz, "%s (HTTP %ld)", cerr[0] ? cerr : curl_easy_strerror(rc), code);
        return -3;
    }
    if (!acc.d) { acc.d = (uint8_t *)calloc(1, 1); }
    *buf = acc.d;
    *len = acc.n;
    return 0;
}

/* ------------------------------------------------------------------ the game's romfs */

static int s_mounted_u, s_mounted_b, s_source;
static char s_status[200] = "";

int game_source(void) { return s_source; }
const char *game_status(void) { return s_status; }

GameFs *game_open(void) {
    const char *roots[2];
    int n = 0;
    Result ru = romfsMountFromTitle(0x0004000E000D7E00ULL, MEDIATYPE_SD, "swu");
    s_mounted_u = R_SUCCEEDED(ru);
    if (s_mounted_u) roots[n++] = "swu:";
    Result rb = romfsMountFromTitle(0x00040000000D7E00ULL, MEDIATYPE_SD, "swb");
    s_mounted_b = R_SUCCEEDED(rb);
    if (s_mounted_b) roots[n++] = "swb:";
    if (n) {
        s_source = 1;
        snprintf(s_status, sizeof s_status, "Game files read from the installed game (update %s, base %s).", s_mounted_u ? "ok" : "none", s_mounted_b ? "ok" : "none");
        return gamefs_open_dirs(roots, n);
    }
    if (fsu_is_dir(GAME_DIR)) {
        s_source = 2;
        roots[0] = GAME_DIR;
        snprintf(s_status, sizeof s_status, "Game files read from the SD folder (romfs mount failed: update 0x%08lX, base 0x%08lX).", (unsigned long)ru, (unsigned long)rb);
        return gamefs_open_dirs(roots, 1);
    }
    s_source = 0;
    snprintf(s_status, sizeof s_status, "Cannot read the game: romfs mount failed (update 0x%08lX, base 0x%08lX) and there is no folder 3ds/SDSWModManager/game on the SD card.", (unsigned long)ru, (unsigned long)rb);
    return NULL;
}

void game_close(GameFs *g) {
    gamefs_close(g);
    if (s_mounted_u) romfsUnmount("swu");
    if (s_mounted_b) romfsUnmount("swb");
    s_mounted_u = s_mounted_b = 0;
}
