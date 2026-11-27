"""PICA200 texture helpers (images are kept in the orientation stored in the file, no flipping): Morton-tiled LA8 / ETC1 / ETC1A4 decode and ETC1A4 / ETC1 encode (used to restyle the Home banner)."""
import struct

from PIL import Image

ETC_TABLE = [(2, 8), (5, 17), (9, 29), (13, 42), (18, 60), (24, 80), (33, 106), (47, 183)]
# Z-order of the 4 blocks / 64 pixels inside an 8x8 tile
BLOCK_ORDER = [(0, 0), (1, 0), (0, 1), (1, 1)]


def morton8(i):
    x = y = 0
    for b in range(3):
        x |= ((i >> (2 * b)) & 1) << b
        y |= ((i >> (2 * b + 1)) & 1) << b
    return x, y


def clamp(v):
    return 0 if v < 0 else 255 if v > 255 else v


def etc1_block_decode(b8):
    """b8: 8 PICA bytes -> list of 16 (r,g,b), indexed [x*4+y]."""
    b = b8[::-1]
    flip, diff = b[3] & 1, (b[3] >> 1) & 1
    t1, t2 = (b[3] >> 5) & 7, (b[3] >> 2) & 7
    if diff:
        r1, g1, b1 = b[0] >> 3, b[1] >> 3, b[2] >> 3
        def sd(v):
            v &= 7
            return v - 8 if v > 3 else v
        r2, g2, b2 = (r1 + sd(b[0])) & 31, (g1 + sd(b[1])) & 31, (b1 + sd(b[2])) & 31
        c1 = tuple((v << 3) | (v >> 2) for v in (r1, g1, b1))
        c2 = tuple((v << 3) | (v >> 2) for v in (r2, g2, b2))
    else:
        c1 = tuple((v << 4) | v for v in (b[0] >> 4, b[1] >> 4, b[2] >> 4))
        c2 = tuple((v << 4) | v for v in (b[0] & 15, b[1] & 15, b[2] & 15))
    msb = (b[4] << 8) | b[5]
    lsb = (b[6] << 8) | b[7]
    out = [None] * 16
    for x in range(4):
        for y in range(4):
            k = x * 4 + y
            idx = (((msb >> k) & 1) << 1) | ((lsb >> k) & 1)
            first = (y < 2) if flip else (x < 2)
            base, tbl = (c1, t1) if first else (c2, t2)
            a, bb = ETC_TABLE[tbl]
            mod = (a, bb, -a, -bb)[idx]
            out[k] = (clamp(base[0] + mod), clamp(base[1] + mod), clamp(base[2] + mod))
    return out


def decode(data, w, h, fmt):
    """fmt: 5 = LA8, 12 = ETC1, 13 = ETC1A4. Returns RGBA image (top-down)."""
    img = Image.new("RGBA", (w, h))
    px = img.load()
    pos = 0
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            if fmt == 5:
                for i in range(64):
                    x, y = morton8(i)
                    a, l = data[pos], data[pos + 1]   # LA8: alpha first, then luminance
                    pos += 2
                    px[tx + x, ty + y] = (l, l, l, a)
            else:
                for bx, by in BLOCK_ORDER:
                    alpha = None
                    if fmt == 13:
                        av = struct.unpack_from("<Q", data, pos)[0]
                        pos += 8
                        alpha = [((av >> (4 * k)) & 15) * 17 for k in range(16)]
                    cols = etc1_block_decode(data[pos:pos + 8])
                    pos += 8
                    for x in range(4):
                        for y in range(4):
                            k = x * 4 + y
                            r, g, b = cols[k]
                            px[tx + bx * 4 + x, ty + by * 4 + y] = (r, g, b, alpha[k] if alpha else 255)
    return img


# ---------------------------------------------------------------- encoder (simple, 4x4 block at a time)

def _err(a, b):
    return (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2


def _quant5(c):
    return tuple(min(31, max(0, round(v * 31 / 255))) for v in c)


def _expand5(q):
    return tuple((v << 3) | (v >> 2) for v in q)


def _quant4(c):
    return tuple(min(15, max(0, round(v * 15 / 255))) for v in c)


def _expand4(q):
    return tuple((v << 4) | v for v in q)


def _best_sub(pixels, base):
    """Best table + indices for a pixel group with a fixed base color. Returns (err, table, [idx])."""
    best = None
    for t, (a, bb) in enumerate(ETC_TABLE):
        idxs, err = [], 0
        for p in pixels:
            cand = []
            for i, m in enumerate((a, bb, -a, -bb)):
                c = (clamp(base[0] + m), clamp(base[1] + m), clamp(base[2] + m))
                cand.append((_err(c, p), i))
            e, i = min(cand)
            idxs.append(i)
            err += e
        if best is None or err < best[0]:
            best = (err, t, idxs)
    return best


def etc1_block_encode(cols):
    """cols: 16 (r,g,b) indexed [x*4+y] -> 8 PICA bytes (standard ETC1 block reversed)."""
    best = None
    for flip in (0, 1):
        groups = []
        for first in (True, False):
            g = [k for k in range(16) if (((k % 4) < 2) if flip else ((k // 4) < 2)) == first]
            groups.append(g)
        means = []
        for g in groups:
            n = len(g)
            means.append(tuple(sum(cols[k][i] for k in g) / n for i in range(3)))
        for mode in (1, 0):                      # differential first, then individual
            if mode == 1:
                q1, q2 = _quant5(means[0]), _quant5(means[1])
                d = tuple(q2[i] - q1[i] for i in range(3))
                if any(v < -4 or v > 3 for v in d):
                    continue
                b1, b2 = _expand5(q1), _expand5(q2)
            else:
                q1, q2 = _quant4(means[0]), _quant4(means[1])
                b1, b2 = _expand4(q1), _expand4(q2)
            sub = [_best_sub([cols[k] for k in groups[0]], b1), _best_sub([cols[k] for k in groups[1]], b2)]
            err = sub[0][0] + sub[1][0]
            if best is None or err < best[0]:
                best = (err, flip, mode, q1, q2, sub, groups)
    err, flip, mode, q1, q2, sub, groups = best
    idx = [0] * 16
    for gi in (0, 1):
        for k, i in zip(groups[gi], sub[gi][2]):
            idx[k] = i
    msb = lsb = 0
    for k in range(16):
        msb |= ((idx[k] >> 1) & 1) << k
        lsb |= (idx[k] & 1) << k
    if mode == 1:
        d = [(q2[i] - q1[i]) & 7 for i in range(3)]
        b0, b1, b2 = (q1[0] << 3) | d[0], (q1[1] << 3) | d[1], (q1[2] << 3) | d[2]
    else:
        b0, b1, b2 = (q1[0] << 4) | q2[0], (q1[1] << 4) | q2[1], (q1[2] << 4) | q2[2]
    b3 = (sub[0][1] << 5) | (sub[1][1] << 2) | (mode << 1) | flip
    std = bytes([b0, b1, b2, b3, msb >> 8, msb & 255, lsb >> 8, lsb & 255])
    return std[::-1]


def encode(img, fmt):
    """img: RGBA top-down (w,h multiples of 8) -> PICA bytes for fmt 12 / 13."""
    img = img.convert("RGBA")
    w, h = img.size
    px = img.load()
    out = bytearray()
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for bx, by in BLOCK_ORDER:
                cols, alpha = [None] * 16, 0
                for x in range(4):
                    for y in range(4):
                        r, g, b, a = px[tx + bx * 4 + x, ty + by * 4 + y]
                        k = x * 4 + y
                        cols[k] = (r, g, b)
                        alpha |= (round(a / 17)) << (4 * k)
                if fmt == 13:
                    out += struct.pack("<Q", alpha)
                out += etc1_block_encode(cols)
    return bytes(out)
