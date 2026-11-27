#include "mjson.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ string buffer */

void sb_init(SBuf *b) { b->d = NULL; b->n = b->cap = 0; }
void sb_free(SBuf *b) { free(b->d); sb_init(b); }

int sb_add(SBuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->n + n + 1) nc *= 2;
        char *p = (char *)realloc(b->d, nc);
        if (!p) return -1;
        b->d = p; b->cap = nc;
    }
    memcpy(b->d + b->n, s, n);
    b->n += n;
    b->d[b->n] = 0;
    return 0;
}

int sb_addf(SBuf *b, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if ((size_t)n < sizeof tmp) return sb_add(b, tmp, (size_t)n);
    char *big = (char *)malloc((size_t)n + 1);
    if (!big) return -1;
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    int rc = sb_add(b, big, (size_t)n);
    free(big);
    return rc;
}

void sb_add_json_str(SBuf *b, const char *s) {
    sb_add(b, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { char e[2] = { '\\', (char)c }; sb_add(b, e, 2); }
        else if (c == '\n') sb_add(b, "\\n", 2);
        else if (c == '\r') sb_add(b, "\\r", 2);
        else if (c == '\t') sb_add(b, "\\t", 2);
        else if (c < 0x20) sb_addf(b, "\\u%04x", c);
        else sb_add(b, (const char *)&c, 1);
    }
    sb_add(b, "\"", 1);
}

/* ------------------------------------------------------------------ parser */

typedef struct { const char *p, *end; char *err; size_t errsz; int depth; } P;

static void fail(P *p, const char *msg) {
    if (p->err && p->errsz && !p->err[0]) snprintf(p->err, p->errsz, "%s at offset %ld", msg, (long)(p->end - p->p));
}

static void ws(P *p) { while (p->p < p->end && (*p->p == ' ' || *p->p == '\t' || *p->p == '\n' || *p->p == '\r')) p->p++; }

static JVal *mk(JType t) {
    JVal *v = (JVal *)calloc(1, sizeof *v);
    if (v) v->t = t;
    return v;
}

void json_free(JVal *v) {
    if (!v) return;
    free(v->s);
    for (size_t i = 0; i < v->n; i++) {
        json_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v);
}

static int hex4(const char *s) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

static void put_utf8(SBuf *b, unsigned cp) {
    char o[4];
    int n;
    if (cp < 0x80) { o[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 63)); n = 2; }
    else if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); n = 3; }
    else { o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63)); n = 4; }
    sb_add(b, o, (size_t)n);
}

static char *parse_string(P *p) {
    SBuf b;
    sb_init(&b);
    p->p++;                                  /* opening quote */
    while (p->p < p->end && *p->p != '"') {
        char c = *p->p++;
        if (c != '\\') { sb_add(&b, &c, 1); continue; }
        if (p->p >= p->end) break;
        c = *p->p++;
        switch (c) {
            case 'n': sb_add(&b, "\n", 1); break;
            case 't': sb_add(&b, "\t", 1); break;
            case 'r': sb_add(&b, "\r", 1); break;
            case 'b': sb_add(&b, "\b", 1); break;
            case 'f': sb_add(&b, "\f", 1); break;
            case 'u': {
                if (p->end - p->p < 4) { fail(p, "bad \\u escape"); sb_free(&b); return NULL; }
                int cp = hex4(p->p);
                p->p += 4;
                if (cp < 0) { fail(p, "bad \\u escape"); sb_free(&b); return NULL; }
                if (cp >= 0xD800 && cp < 0xDC00 && p->end - p->p >= 6 && p->p[0] == '\\' && p->p[1] == 'u') {
                    int lo = hex4(p->p + 2);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p->p += 6; }
                }
                put_utf8(&b, (unsigned)cp);
                break;
            }
            default: sb_add(&b, &c, 1); break;
        }
    }
    if (p->p >= p->end) { fail(p, "unterminated string"); sb_free(&b); return NULL; }
    p->p++;                                  /* closing quote */
    if (!b.d) { b.d = (char *)malloc(1); if (b.d) b.d[0] = 0; }
    return b.d;
}

static JVal *parse_value(P *p);

static int push(JVal *v, JVal *item, char *key) {
    JVal **ni = (JVal **)realloc(v->items, (v->n + 1) * sizeof(JVal *));
    if (!ni) return -1;
    v->items = ni;
    if (v->t == J_OBJ) {
        char **nk = (char **)realloc(v->keys, (v->n + 1) * sizeof(char *));
        if (!nk) return -1;
        v->keys = nk;
        v->keys[v->n] = key;
    }
    v->items[v->n++] = item;
    return 0;
}

static JVal *parse_value(P *p) {
    if (++p->depth > 64) { fail(p, "too deep"); return NULL; }
    ws(p);
    JVal *v = NULL;
    if (p->p >= p->end) { fail(p, "unexpected end"); p->depth--; return NULL; }
    char c = *p->p;
    if (c == '{') {
        v = mk(J_OBJ);
        p->p++;
        ws(p);
        if (p->p < p->end && *p->p == '}') { p->p++; p->depth--; return v; }
        for (;;) {
            ws(p);
            if (p->p >= p->end || *p->p != '"') { fail(p, "object key expected"); json_free(v); p->depth--; return NULL; }
            char *k = parse_string(p);
            if (!k) { json_free(v); p->depth--; return NULL; }
            ws(p);
            if (p->p >= p->end || *p->p != ':') { fail(p, "':' expected"); free(k); json_free(v); p->depth--; return NULL; }
            p->p++;
            JVal *item = parse_value(p);
            if (!item || push(v, item, k) < 0) { free(k); json_free(item); json_free(v); p->depth--; return NULL; }
            ws(p);
            if (p->p < p->end && *p->p == ',') { p->p++; continue; }
            if (p->p < p->end && *p->p == '}') { p->p++; break; }
            fail(p, "',' or '}' expected");
            json_free(v); p->depth--; return NULL;
        }
    } else if (c == '[') {
        v = mk(J_ARR);
        p->p++;
        ws(p);
        if (p->p < p->end && *p->p == ']') { p->p++; p->depth--; return v; }
        for (;;) {
            JVal *item = parse_value(p);
            if (!item || push(v, item, NULL) < 0) { json_free(item); json_free(v); p->depth--; return NULL; }
            ws(p);
            if (p->p < p->end && *p->p == ',') { p->p++; continue; }
            if (p->p < p->end && *p->p == ']') { p->p++; break; }
            fail(p, "',' or ']' expected");
            json_free(v); p->depth--; return NULL;
        }
    } else if (c == '"') {
        v = mk(J_STR);
        v->s = parse_string(p);
        if (!v->s) { json_free(v); p->depth--; return NULL; }
    } else if (!strncmp(p->p, "true", 4)) { v = mk(J_BOOL); v->b = 1; p->p += 4; }
    else if (!strncmp(p->p, "false", 5)) { v = mk(J_BOOL); p->p += 5; }
    else if (!strncmp(p->p, "null", 4)) { v = mk(J_NULL); p->p += 4; }
    else if (c == '-' || (c >= '0' && c <= '9')) {
        char *e;
        double d = strtod(p->p, &e);
        if (e == p->p) { fail(p, "bad number"); p->depth--; return NULL; }
        v = mk(J_NUM);
        v->num = d;
        p->p = e;
    } else { fail(p, "unexpected character"); p->depth--; return NULL; }
    p->depth--;
    return v;
}

JVal *json_parse(const char *text, size_t len, char *err, size_t errsz) {
    if (err && errsz) err[0] = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) { text += 3; len -= 3; }
    P p = { text, text + len, err, errsz, 0 };
    JVal *v = parse_value(&p);
    if (!v) return NULL;
    ws(&p);
    if (p.p != p.end) { fail(&p, "trailing characters"); json_free(v); return NULL; }
    return v;
}

const JVal *json_get(const JVal *obj, const char *key) {
    if (!obj || obj->t != J_OBJ) return NULL;
    for (size_t i = 0; i < obj->n; i++) if (!strcmp(obj->keys[i], key)) return obj->items[i];
    return NULL;
}

const char *json_str(const JVal *v, const char *def) { return (v && v->t == J_STR) ? v->s : def; }
int json_bool(const JVal *v, int def) { return (v && v->t == J_BOOL) ? v->b : def; }

int json_scalar_text(const JVal *v, char *out, size_t cap) {
    if (!v) return -1;
    if (v->t == J_STR) return snprintf(out, cap, "%s", v->s);
    if (v->t == J_NUM) {
        if (v->num == (double)(long long)v->num && v->num > -1e15 && v->num < 1e15) return snprintf(out, cap, "%lld", (long long)v->num);
        return snprintf(out, cap, "%.9g", v->num);
    }
    if (v->t == J_BOOL) return snprintf(out, cap, "%s", v->b ? "true" : "false");
    return -1;
}
