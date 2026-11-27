/* Self update: a small manifest (store/app.json) says which CIA is the latest and how to verify it. */
#ifndef UPDATER_H
#define UPDATER_H

#include <stddef.h>
#include <stdint.h>

#define APP_MANIFEST_URL "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main/store/app.json"

typedef struct { char version[24], url[300], sha256[72], notes[200]; uint32_t size; } AppUpdate;

/* 0 = valid manifest (schema 1, https url, sha256, size) */
int updater_parse(const char *json, size_t len, AppUpdate *out, char *err, size_t errsz);
/* 0 = the CIA matches size and hash and looks like a CIA */
int updater_check_cia(const AppUpdate *u, const uint8_t *data, size_t len, char *err, size_t errsz);

#endif
