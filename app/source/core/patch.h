/* Patch engine: applies the "ops" of a patches/*.json file to a parsed .bxml (semantics in docs/MOD_FORMAT.md). */
#ifndef PATCH_H
#define PATCH_H

#include "lmxb.h"
#include "mjson.h"

/* 0 on success; on failure err says why (e.g. "nothing matches tag=string key=x") */
int patch_apply_ops(LxDoc *d, const JVal *ops, char *err, size_t errsz);

#endif
