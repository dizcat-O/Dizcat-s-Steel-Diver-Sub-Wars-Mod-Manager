#include "urlcheck.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int url_host(const char *url, char *out, size_t n) {
    const char *p = strstr(url, "://");
    if (!p) return -1;
    p += 3;
    size_t l = strcspn(p, ":/");
    if (!l || l >= n) return -1;
    memcpy(out, p, l);
    out[l] = 0;
    return 0;
}

int url_is_lan_http(const char *url) {
    if (strncmp(url, "http://", 7) != 0) return 0;
    const char *p = url + 7;
    int oct[4];
    for (int i = 0; i < 4; i++) {
        char *end;
        if (*p < '0' || *p > '9') return 0;
        long v = strtol(p, &end, 10);
        if (v < 0 || v > 255 || end - p > 3) return 0;
        oct[i] = (int)v;
        p = end;
        if (i < 3) { if (*p != '.') return 0; p++; }
    }
    if (*p == ':') { p++; if (*p < '0' || *p > '9') return 0; while (*p >= '0' && *p <= '9') p++; }
    if (*p != '/' && *p != 0) return 0;
    return oct[0] == 10 || (oct[0] == 172 && oct[1] >= 16 && oct[1] <= 31) || (oct[0] == 192 && oct[1] == 168);
}

int url_allowed(const char *url, int lan_ok) {
    if (!strncmp(url, "https://", 8)) return 1;
    return lan_ok && url_is_lan_http(url);
}
