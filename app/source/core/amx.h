/* Pawn AMX scripts of the game (compact encoded): just enough to rewrite text constants of the data section. */
#ifndef AMX_H
#define AMX_H

#include <stddef.h>
#include <stdint.h>
#include "mjson.h"

/* Applies the ops of an "amx" patch ({"replace_code": {"find": [cells], "with": [cells]}} is the other op) ({"replace_string": {"find": "a", "with": "b", "occurrence": 0}}, "optional") to one script.
   Returns the number of strings changed (0 = the script has none of them, *out stays NULL) or -1 (err says why).
   On success with >0 changes *out is the malloc'ed new file. */
int amx_apply_ops(const uint8_t *src, size_t len, const JVal *ops, uint8_t **out, size_t *out_len, char *err, size_t errsz);

#endif
