"""Nintendo BCSTM (DSP-ADPCM) reader/writer, enough to replace a music stream of the game.

The writer takes the game's own stream file as a *template* (it keeps every header field, flag and the DSP coefficients
of the original) and rebuilds the sample data, SEEK block and counters for new audio. Nothing of the original audio is kept.
Layout verified against the game's streams: INFO (stream info, channel info), SEEK (yn1/yn2 per block and channel), DATA.
"""
import struct

import numpy as np

SAMPLES_PER_FRAME = 14
BYTES_PER_FRAME = 8


def _align(n, a):
    return (n + a - 1) // a * a


class Template:
    def __init__(self, data):
        if data[:4] != b"CSTM":
            raise ValueError("not a BCSTM file")
        self.data = bytearray(data)
        nb = struct.unpack_from("<H", data, 0x10)[0]
        refs = {}
        for i in range(nb):
            flag, _, off, size = struct.unpack_from("<HHII", data, 0x14 + i * 12)
            refs[flag] = (off, size)
        self.info_off, self.info_size = refs[0x4000]
        self.seek_off, self.seek_size = refs[0x4001]
        self.data_off, self.data_size = refs[0x4002]
        base = self.info_off + 8
        r = [struct.unpack_from("<HHI", data, base + i * 8) for i in range(3)]
        self.sinfo = base + r[0][2]
        self.cinfo = base + r[2][2]
        (self.codec, self.loop, self.channels, _regions, self.rate, self.loop_start, self.frames, self.nblocks, self.block_size,
         self.block_samples, self.last_size, self.last_samples, self.last_padded, self.seek_entry, self.seek_interval) = \
            struct.unpack_from("<BBBBIIIIIIIIIII", data, self.sinfo)
        if self.codec != 2:
            raise ValueError("template must be DSP-ADPCM")
        n = struct.unpack_from("<I", data, self.cinfo)[0]
        self.coefs = []
        self.chan_dsp = []
        for i in range(n):
            _, _, off = struct.unpack_from("<HHI", data, self.cinfo + 4 + i * 8)
            o = self.cinfo + 4 + i * 8 + off if False else self.cinfo + struct.unpack_from("<HHI", data, self.cinfo + 4 + i * 8)[2]
            _f, _p, off2 = struct.unpack_from("<HHI", data, o)
            d = o + off2
            self.chan_dsp.append(d)
            self.coefs.append(np.array(struct.unpack_from("<16h", data, d), dtype=np.int64).reshape(8, 2))


def decode_channel(frames_bytes, coefs, nsamples, hist=(0, 0)):
    """Decode a run of DSP-ADPCM frames of one channel to int16 numpy array."""
    out = np.zeros(nsamples, dtype=np.int16)
    h1, h2 = hist
    pos = 0
    for f in range(len(frames_bytes) // BYTES_PER_FRAME):
        fr = frames_bytes[f * 8:(f + 1) * 8]
        ps = fr[0]
        c1, c2 = coefs[ps >> 4]
        scale = 1 << (ps & 15)
        for i in range(14):
            if pos >= nsamples:
                return out, (h1, h2)
            b = fr[1 + i // 2]
            n = (b >> 4) if i % 2 == 0 else (b & 15)
            if n >= 8:
                n -= 16
            v = (((n * scale) << 11) + 1024 + int(c1) * h1 + int(c2) * h2) >> 11
            v = max(-32768, min(32767, v))
            out[pos] = v
            pos += 1
            h2, h1 = h1, v
    return out, (h1, h2)


def encode_channel(x, coefs, start_hist=(0, 0)):
    """x: int array of samples (any length). Returns (bytes, (h1s, h2s)): the encoded frames and the two history samples at the start of every
    14-sample frame. The predictor and the scale of each frame are chosen on the original signal (vectorized), then every frame is quantized once
    with the decoder's own history (a retry with a larger scale only when a value clips): fast enough for whole songs."""
    n = len(x)
    nfr = (n + 13) // 14
    xp = np.zeros(nfr * 14, dtype=np.int64)
    xp[:n] = x
    C1 = [int(c[0]) for c in coefs]
    C2 = [int(c[1]) for c in coefs]
    ext = np.concatenate((np.zeros(2, dtype=np.int64), xp))
    best_p = np.zeros(nfr, dtype=np.int64)
    best_max = np.zeros(nfr, dtype=np.int64)
    CH = 60000
    for f0 in range(0, nfr, CH):
        f1 = min(nfr, f0 + CH)
        lo, hi = f0 * 14, f1 * 14
        cur, x1, x2 = ext[lo + 2:hi + 2], ext[lo + 1:hi + 1], ext[lo:hi]
        sad = np.empty((8, f1 - f0), dtype=np.int64)
        mx = np.empty((8, f1 - f0), dtype=np.int64)
        for pi in range(8):
            r = np.abs(cur - ((C1[pi] * x1 + C2[pi] * x2 + 1024) >> 11)).reshape(-1, 14)
            sad[pi] = r.sum(axis=1)
            mx[pi] = r.max(axis=1)
        bp = sad.argmin(axis=0)
        best_p[f0:f1] = bp
        best_max[f0:f1] = mx[bp, np.arange(f1 - f0)]
    se_arr = np.zeros(nfr, dtype=np.int64)
    for k in range(12):                                  # smallest scale exponent whose range covers the open loop residual
        se_arr += best_max > (7 * (1 << k) + (1 << k) // 2)
    xl = xp.tolist()
    bpl, sel = best_p.tolist(), se_arr.tolist()
    out = bytearray(nfr * 8)
    h1s = np.zeros(nfr, dtype=np.int32)
    h2s = np.zeros(nfr, dtype=np.int32)
    h1, h2 = start_hist
    for f in range(nfr):
        h1s[f] = h1
        h2s[f] = h2
        pi = bpl[f]
        c1, c2 = C1[pi], C2[pi]
        se = sel[f]
        base = f * 14
        while True:
            scale = 1 << se
            half = scale >> 1
            a1, a2 = h1, h2
            nibs = []
            ok = True
            for i in range(14):
                pred = (c1 * a1 + c2 * a2 + 1024) >> 11
                q = (xl[base + i] - pred + half) // scale
                if q < -8:
                    q = -8
                    ok = False
                elif q > 7:
                    q = 7
                    ok = False
                v = (((q * scale) << 11) + 1024 + c1 * a1 + c2 * a2) >> 11
                if v > 32767:
                    v = 32767
                elif v < -32768:
                    v = -32768
                nibs.append(q & 15)
                a2, a1 = a1, v
            if ok or se >= 12:
                break
            se += 1
        h1, h2 = a1, a2
        o = f * 8
        out[o] = (pi << 4) | se
        for i in range(7):
            out[o + 1 + i] = (nibs[2 * i] << 4) | nibs[2 * i + 1]
    return bytes(out), (h1s, h2s)


def build(template: Template, pcm: np.ndarray, rate: int, loop_start: int = 0):
    """pcm: int16 array (frames, channels). Returns the new BCSTM file as bytes."""
    t = template
    frames, chans = pcm.shape
    if chans != t.channels:
        raise ValueError(f"template has {t.channels} channels, audio has {chans}")
    bs, bsamp = t.block_size, t.block_samples
    nblocks = (frames + bsamp - 1) // bsamp
    last_samples = frames - (nblocks - 1) * bsamp
    last_size = _align((last_samples + 13) // 14 * 8, 1)
    last_padded = _align(last_size, 0x20)
    chan_bytes, chan_hists = [], []
    for c in range(chans):
        b, h = encode_channel(pcm[:, c], t.coefs[c])
        chan_bytes.append(b)
        chan_hists.append(h)
    # SEEK: history at the start of each block
    fpb = bsamp // 14
    seek = bytearray()
    for blk in range(nblocks):
        for c in range(chans):
            h1, h2 = int(chan_hists[c][0][blk * fpb]), int(chan_hists[c][1][blk * fpb])
            seek += struct.pack("<hh", h1, h2)
    seek_size = _align(8 + len(seek), 0x20)
    seek_block = b"SEEK" + struct.pack("<I", seek_size) + bytes(seek) + bytes(seek_size - 8 - len(seek))
    # DATA
    payload = bytearray()
    for blk in range(nblocks):
        last = blk == nblocks - 1
        for c in range(chans):
            chunk = chan_bytes[c][blk * bs:(blk + 1) * bs] if not last else chan_bytes[c][blk * bs:]
            size = last_padded if last else bs
            payload += chunk + bytes(size - len(chunk))
    data_size = 0x20 + len(payload)
    data_block = b"DATA" + struct.pack("<I", data_size) + bytes(0x18) + bytes(payload)
    # header + INFO from the template, patched
    info_block = bytearray(t.data[t.info_off:t.info_off + t.info_size])
    sinfo = t.sinfo - t.info_off
    struct.pack_into("<IIIIIIIIIII", info_block, sinfo + 4, rate, loop_start, frames, nblocks, bs, bsamp, last_size, last_samples, last_padded,
                     t.seek_entry, t.seek_interval)
    for c in range(chans):
        d = t.chan_dsp[c] - t.info_off
        first_ps = chan_bytes[c][0]
        struct.pack_into("<hhh", info_block, d + 32, first_ps, 0, 0)
        lf = (loop_start // 14)
        lps = chan_bytes[c][lf * 8]
        lh1, lh2 = (int(chan_hists[c][0][lf]), int(chan_hists[c][1][lf])) if lf < len(chan_hists[c][0]) else (0, 0)
        struct.pack_into("<hhh", info_block, d + 38, lps, lh1, lh2)
    header = bytearray(t.data[:t.info_off])
    seek_off = t.info_off + len(info_block)
    data_off = seek_off + len(seek_block)
    struct.pack_into("<I", header, 0x0C, data_off + len(data_block))
    struct.pack_into("<HHII", header, 0x14, 0x4000, 0, t.info_off, len(info_block))
    struct.pack_into("<HHII", header, 0x20, 0x4001, 0, seek_off, len(seek_block))
    struct.pack_into("<HHII", header, 0x2C, 0x4002, 0, data_off, len(data_block))
    return bytes(header) + bytes(info_block) + seek_block + data_block


def decode_file(data):
    """Whole file to int16 (frames, channels) + rate; used by the tests."""
    t = Template(data)
    chans = t.channels
    out = [[] for _ in range(chans)]
    pos = t.data_off + 0x20
    hist = [(0, 0)] * chans
    for blk in range(t.nblocks):
        last = blk == t.nblocks - 1
        size = t.last_padded if last else t.block_size
        samples = t.last_samples if last else t.block_samples
        for c in range(chans):
            chunk = data[pos:pos + size]
            pos += size
            pcm, hist[c] = decode_channel(chunk, t.coefs[c], samples, hist[c])
            out[c].append(pcm)
    return np.stack([np.concatenate(o) for o in out], axis=1), t.rate
