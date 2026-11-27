/* Small portable file helpers (3DS newlib and Windows hosts). Paths use '/'. */
#ifndef FSUTIL_H
#define FSUTIL_H

#include <stddef.h>
#include <stdint.h>

int fsu_read_file(const char *path, uint8_t **buf, size_t *len);        /* malloc'ed buffer, 0 on success */
int fsu_write_file(const char *path, const uint8_t *buf, size_t len);   /* creates parent folders */
int fsu_mkdirs(const char *path);
int fsu_exists(const char *path);
int fsu_is_dir(const char *path);
int fsu_remove(const char *path);                                       /* file */
int fsu_rmdir_empty(const char *path);                                  /* only if empty */

typedef int (*fsu_name_cb)(const char *name, int is_dir, void *ctx);    /* return non-zero to stop */
int fsu_list(const char *dir, fsu_name_cb cb, void *ctx);

/* every file below root as a root-relative path ("a/b.txt"), recursively */
typedef int (*fsu_file_cb)(const char *rel, void *ctx);
int fsu_walk_files(const char *root, const char *rel_dir, fsu_file_cb cb, void *ctx);

/* glob with '*' (any chars, '/' included) and '?' */
int fsu_glob_match(const char *pattern, const char *text);

#endif
