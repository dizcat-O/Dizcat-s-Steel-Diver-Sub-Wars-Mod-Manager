#include "amx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HDR_SIZE 56

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* cells are packed in 7 bit groups, most significant group first, bit 7 = more follow, bit 6 of the first byte = sign */
static int encode_cell(uint32_t c, uint8_t *o) {
    int32_t v = (int32_t)c;
    uint8_t g[6];
    int n = 0;
    for (;;) {
        uint8_t b = (uint8_t)(v & 0x7F);
        v >>= 7;
        g[n++] = b;
        if ((v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40))) break;
    }
    if (n == 5 && (g[4] & 0xF) >= 0x8 && (g[4] & 0xF) <= 0xC) g[4] &= 0x0F;     /* the game's packer zero-extends these */
    for (int i = 0; i < n; i++) o[i] = (uint8_t)(g[n - 1 - i] | (i < n - 1 ? 0x80 : 0));
    return n;
}

int amx_apply_ops(const uint8_t *src, size_t len, const JVal *ops, uint8_t **out, size_t *out_len, char *err, size_t errsz) {
    *out = NULL;
    if (len < HDR_SIZE || src[4] != 0xE0 || src[5] != 0xF1 || !(src[8] & 4)) { snprintf(err, errsz, "not a compact AMX script"); return -1; }
    uint32_t size = rd32(src), cod = rd32(src + 12), dat = rd32(src + 16), hea = rd32(src + 20);
    if (size > len || cod < HDR_SIZE || cod > size || dat < cod || hea < dat || (dat - cod) % 4 || (hea - cod) % 4 || (hea - cod) > (16u << 20)) {
        snprintf(err, errsz, "damaged AMX header");
        return -1;
    }
    size_t ncells = (hea - cod) / 4, ncode = (dat - cod) / 4;
    uint32_t *cells = (uint32_t *)malloc(ncells * 4 + 4);
    if (!cells) { snprintf(err, errsz, "out of memory"); return -1; }
    size_t pos = cod, k = 0;
    while (pos < size && k < ncells) {
        uint8_t b = src[pos++];
        int32_t c = (b & 0x40) ? -1 : 0;
        for (;;) {
            c = (int32_t)(((uint32_t)c << 7) | (b & 0x7F));
            if (!(b & 0x80)) break;
            if (pos >= size) { free(cells); snprintf(err, errsz, "damaged AMX body"); return -1; }
            b = src[pos++];
        }
        cells[k++] = (uint32_t)c;
    }
    if (k != ncells || pos != size) { free(cells); snprintf(err, errsz, "damaged AMX body"); return -1; }
    uint32_t *data = cells + ncode;
    size_t ndata = ncells - ncode;

    int changed = 0, rc = 0;
    for (size_t o = 0; o < ops->n && rc == 0; o++) {
        const JVal *op = ops->items[o];
        const JVal *rcode = json_get(op, "replace_code");
        if (rcode) {                                       /* a run of code cells, same length (jumps are relative, so it moves with the code) */
            const JVal *fa = json_get(rcode, "find"), *wa = json_get(rcode, "with"), *oc2 = json_get(rcode, "occurrence");
            uint32_t fc[64], wc[64];
            size_t cn = fa && fa->t == J_ARR ? fa->n : 0;
            if (!cn || cn > 64 || !wa || wa->t != J_ARR || wa->n != cn) { snprintf(err, errsz, "replace_code: 'find' and 'with' must be lists of 1 to 64 cells, same length"); rc = -1; break; }
            for (size_t k = 0; k < cn && rc == 0; k++) {
                if (fa->items[k]->t != J_NUM || wa->items[k]->t != J_NUM) { snprintf(err, errsz, "replace_code: cells are numbers"); rc = -1; }
                fc[k] = (uint32_t)(int32_t)fa->items[k]->num;
                wc[k] = (uint32_t)(int32_t)wa->items[k]->num;
            }
            if (rc) break;
            int want2 = (oc2 && oc2->t == J_NUM && oc2->num >= 0) ? (int)oc2->num : 0, seen2 = 0, done2 = 0;
            for (size_t i = 0; i + cn <= ncode && !done2; i++) {
                size_t k = 0;
                while (k < cn && cells[i + k] == fc[k]) k++;
                if (k != cn || seen2++ != want2) continue;
                for (k = 0; k < cn; k++) cells[i + k] = wc[k];
                changed++; done2 = 1;
            }
            if (!done2 && !json_get(op, "optional")) { snprintf(err, errsz, "replace_code: code not found (occurrence %d)", want2); rc = -1; }
            continue;
        }
        const JVal *rs = json_get(op, "replace_string");
        if (!rs) { snprintf(err, errsz, "unknown amx op (use replace_string or replace_code)"); rc = -1; break; }
        const char *find = json_str(json_get(rs, "find"), ""), *with = json_str(json_get(rs, "with"), "");
        const JVal *oc = json_get(rs, "occurrence");
        int want = (oc && oc->t == J_NUM && oc->num >= 0) ? (int)oc->num : 0;
        size_t fl = strlen(find), wl = strlen(with);
        if (!fl || wl > fl) { snprintf(err, errsz, "replace_string: 'with' must not be longer than 'find'"); rc = -1; break; }
        for (size_t i = 0; i < wl; i++) if ((unsigned char)with[i] < 32 || (unsigned char)with[i] > 126) { snprintf(err, errsz, "replace_string: printable ASCII only"); rc = -1; break; }
        if (rc) break;
        int seen = 0, done = 0;
        for (size_t i = 0; i + fl < ndata && !done; i++) {
            if (i && data[i - 1] >= 32 && data[i - 1] < 127) continue;           /* must start a string */
            size_t j = 0;
            while (j < fl && data[i + j] == (unsigned char)find[j]) j++;
            if (j != fl || data[i + fl] != 0) continue;
            if (seen++ != want) continue;
            for (size_t m = 0; m < fl; m++) data[i + m] = m < wl ? (unsigned char)with[m] : 0;
            changed++; done = 1;
        }
        if (!done && !json_get(op, "optional")) { snprintf(err, errsz, "string \"%s\" (occurrence %d) not found", find, want); rc = -1; }
    }
    if (rc || !changed) { free(cells); return rc ? -1 : 0; }

    uint8_t *body = (uint8_t *)malloc(ncells * 5 + 8);
    if (!body) { free(cells); snprintf(err, errsz, "out of memory"); return -1; }
    size_t bl = 0;
    for (size_t i = 0; i < ncells; i++) bl += (size_t)encode_cell(cells[i], body + bl);
    free(cells);
    size_t tail = len - size, total = cod + bl + tail;
    uint8_t *res = (uint8_t *)malloc(total);
    if (!res) { free(body); snprintf(err, errsz, "out of memory"); return -1; }
    memcpy(res, src, cod);
    memcpy(res + cod, body, bl);
    memcpy(res + cod + bl, src + size, tail);
    wr32(res, (uint32_t)(cod + bl + tail));
    free(body);
    *out = res; *out_len = total;
    return changed;
}
