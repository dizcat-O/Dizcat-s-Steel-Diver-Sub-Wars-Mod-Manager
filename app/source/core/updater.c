#include "updater.h"
#include "mjson.h"
#include "sha256.h"
#include "store.h"
#include <stdio.h>
#include <string.h>

int updater_parse(const char *json, size_t len, AppUpdate *out, char *err, size_t errsz) {
    memset(out, 0, sizeof *out);
    JVal *j = json_parse(json, len, err, errsz);
    if (!j) return -1;
    const JVal *schema = json_get(j, "schema");
    snprintf(out->version, sizeof out->version, "%s", json_str(json_get(j, "version"), ""));
    snprintf(out->url, sizeof out->url, "%s", json_str(json_get(j, "url"), ""));
    snprintf(out->sha256, sizeof out->sha256, "%s", json_str(json_get(j, "sha256"), ""));
    snprintf(out->notes, sizeof out->notes, "%s", json_str(json_get(j, "notes"), ""));
    const JVal *sz = json_get(j, "size");
    out->size = (sz && sz->t == J_NUM && sz->num > 0) ? (uint32_t)sz->num : 0;
    int ok = schema && schema->t == J_NUM && (int)schema->num == 1 && out->version[0] && out->size > 0 &&
             strlen(out->sha256) == 64 && !strncmp(out->url, "https://", 8);
    json_free(j);
    if (!ok) { if (err && errsz) snprintf(err, errsz, "invalid update manifest"); return -1; }
    return 0;
}

int updater_check_cia(const AppUpdate *u, const uint8_t *data, size_t len, char *err, size_t errsz) {
    if (len != u->size) { if (err && errsz) snprintf(err, errsz, "size mismatch (%lu, expected %lu)", (unsigned long)len, (unsigned long)u->size); return -1; }
    if (len < 0x2020 || data[0] != 0x20 || data[1] != 0x20 || data[2] || data[3]) { if (err && errsz) snprintf(err, errsz, "not a CIA file"); return -1; }
    char hex[65];
    sha256_hex(data, len, hex);
    if (strcmp(hex, u->sha256) != 0) { if (err && errsz) snprintf(err, errsz, "hash mismatch, file refused"); return -1; }
    return 0;
}
