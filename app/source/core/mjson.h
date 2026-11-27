/* Minimal JSON reader (objects, arrays, strings, numbers, bools, null) + a growable string buffer. No dependencies. */
#ifndef MJSON_H
#define MJSON_H

#include <stddef.h>
#include <stdint.h>

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct JVal {
    JType t;
    double num;
    int b;
    char *s;                 /* J_STR */
    struct JVal **items;     /* J_ARR items / J_OBJ values */
    char **keys;             /* J_OBJ keys */
    size_t n;
} JVal;

JVal *json_parse(const char *text, size_t len, char *err, size_t errsz);
void json_free(JVal *v);
const JVal *json_get(const JVal *obj, const char *key);              /* NULL if missing / not an object */
const char *json_str(const JVal *v, const char *def);               /* string value or def */
int json_bool(const JVal *v, int def);
/* text form of a scalar as the patch engine compares / assigns it ("5", "0.3", "abc"); returns len or -1 */
int json_scalar_text(const JVal *v, char *out, size_t cap);

/* growable buffer */
typedef struct { char *d; size_t n, cap; } SBuf;
void sb_init(SBuf *b);
void sb_free(SBuf *b);
int sb_add(SBuf *b, const char *s, size_t n);
int sb_addf(SBuf *b, const char *fmt, ...);
void sb_add_json_str(SBuf *b, const char *s);                       /* quoted + escaped */

#endif
