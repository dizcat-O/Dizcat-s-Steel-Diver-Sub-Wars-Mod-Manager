/* Community store index (docs/STORE.md): parsing and the check of a downloaded package. */
#ifndef STORE_H
#define STORE_H

#include <stddef.h>
#include <stdint.h>

#define STORE_INDEX_URL "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main/store/index.json"

typedef struct {
    char id[64], name[96], version[24], author[64], desc[480], tags[96];
    char url[300], sha256[72], preview[300];
    uint32_t size;
    int icon;                /* -1 = pick from the id */
} StoreEntry;

typedef struct { StoreEntry *e; int n; } StoreList;

int store_parse(const char *json, size_t len, StoreList *out, char *err, size_t errsz);
/* same, lan_ok: urls may be plain http on a private network address (a local store added by the user) */
int store_parse_ex(const char *json, size_t len, StoreList *out, char *err, size_t errsz, int lan_ok);
/* appends the entries of src (ids not already listed) to dst, at most max in total; frees src */
void store_append(StoreList *dst, StoreList *src, int max);
void store_free(StoreList *l);
/* 0 = ok, otherwise the package is rejected (wrong size or hash) */
int store_check_package(const StoreEntry *e, const uint8_t *data, size_t len, char *err, size_t errsz);
/* compare dotted versions: <0, 0, >0 */
int version_cmp(const char *a, const char *b);

#endif
