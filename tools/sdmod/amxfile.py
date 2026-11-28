"""Pawn AMX reader/writer for the game's compact-encoded .amx scripts (opcode set of Pawn 3.x, BREAK=137, SYSREQ_N=135).

Amx(data) gives .code / .data as lists of unsigned 32-bit cells, the natives and publics, and to_bytes() writes the file back
(compact encoding, header fixed up). Unmodified files round-trip byte for byte.
"""
import struct

HDR = "<IHBBHHIIIIiIIIIII"          # size magic fver aver flags defsize cod dat hea stp cip publics natives libs pubvars tags nametable
HDR_FIELDS = "size magic fver aver flags defsize cod dat hea stp cip publics natives libs pubvars tags nametable".split()

OPS = """NONE LOAD_PRI LOAD_ALT LOAD_S_PRI LOAD_S_ALT LREF_PRI LREF_ALT LREF_S_PRI LREF_S_ALT LOAD_I LODB_I CONST_PRI CONST_ALT
ADDR_PRI ADDR_ALT STOR_PRI STOR_ALT STOR_S_PRI STOR_S_ALT SREF_PRI SREF_ALT SREF_S_PRI SREF_S_ALT STOR_I STRB_I LIDX LIDX_B
IDXADDR IDXADDR_B ALIGN_PRI ALIGN_ALT LCTRL SCTRL MOVE_PRI MOVE_ALT XCHG PUSH_PRI PUSH_ALT PUSH_R PUSH_C PUSH PUSH_S POP_PRI
POP_ALT STACK HEAP PROC RET RETN CALL CALL_PRI JUMP JREL JZER JNZ JEQ JNEQ JLESS JLEQ JGRTR JGEQ JSLESS JSLEQ JSGRTR JSGEQ SHL SHR
SSHR SHL_C_PRI SHL_C_ALT SHR_C_PRI SHR_C_ALT SMUL SDIV SDIV_ALT UMUL UDIV UDIV_ALT ADD SUB SUB_ALT AND OR XOR NOT NEG INVERT
ADD_C SMUL_C ZERO_PRI ZERO_ALT ZERO ZERO_S SIGN_PRI SIGN_ALT EQ NEQ LESS LEQ GRTR GEQ SLESS SLEQ SGRTR SGEQ EQ_C_PRI EQ_C_ALT
INC_PRI INC_ALT INC INC_S INC_I DEC_PRI DEC_ALT DEC DEC_S DEC_I MOVS CMPS FILL HALT BOUNDS SYSREQ_PRI SYSREQ_C FILE LINE SYMBOL
SRANGE JUMP_PRI SWITCH CASETBL SWAP_PRI SWAP_ALT PUSHADDR NOP SYSREQ_N SYMTAG BREAK
PUSH2_C PUSH2 PUSH2_S PUSH2_ADR PUSH3_C PUSH3 PUSH3_S PUSH3_ADR PUSH4_C PUSH4 PUSH4_S PUSH4_ADR PUSH5_C PUSH5 PUSH5_S PUSH5_ADR
LOAD_BOTH LOAD_S_BOTH CONST CONST_S""".split()
OP = {n: i for i, n in enumerate(OPS)}
NOPERANDS = {n: 0 for n in OPS}
for n in ("LOAD_PRI LOAD_ALT LOAD_S_PRI LOAD_S_ALT LREF_PRI LREF_ALT LREF_S_PRI LREF_S_ALT LODB_I CONST_PRI CONST_ALT ADDR_PRI ADDR_ALT "
          "STOR_PRI STOR_ALT STOR_S_PRI STOR_S_ALT SREF_PRI SREF_ALT SREF_S_PRI SREF_S_ALT STRB_I IDXADDR_B ALIGN_PRI ALIGN_ALT LCTRL SCTRL "
          "PUSH_R PUSH_C PUSH PUSH_S STACK HEAP CALL JUMP JREL JZER JNZ JEQ JNEQ JLESS JLEQ JGRTR JGEQ JSLESS JSLEQ JSGRTR JSGEQ "
          "SHL_C_PRI SHL_C_ALT SHR_C_PRI SHR_C_ALT ADD_C SMUL_C ZERO ZERO_S EQ_C_PRI EQ_C_ALT INC INC_S DEC DEC_S MOVS CMPS FILL HALT BOUNDS "
          "SYSREQ_C SWITCH PUSHADDR LIDX_B SYMTAG").split():
    NOPERANDS[n] = 1
NOPERANDS["LIDX_B"] = 1
for _n in range(2, 6):
    for _suf in ("_C", "", "_S", "_ADR"):
        NOPERANDS[f"PUSH{_n}{_suf}"] = _n
NOPERANDS["LOAD_BOTH"] = NOPERANDS["LOAD_S_BOTH"] = NOPERANDS["CONST"] = NOPERANDS["CONST_S"] = 2
NOPERANDS["SYSREQ_N"] = 2
NOPERANDS["FILE"] = 2
NOPERANDS["LINE"] = 2
NOPERANDS["SYMBOL"] = 2
NOPERANDS["SRANGE"] = 2


def encode_cell(v):
    v &= 0xFFFFFFFF
    if v & 0x80000000:
        v -= 1 << 32
    groups = []
    while True:
        g = v & 0x7F
        v >>= 7
        groups.append(g)
        if (v == 0 and not g & 0x40) or (v == -1 and g & 0x40):
            break
    if len(groups) == 5 and 0x8 <= groups[4] & 0xF <= 0xC:
        groups[4] &= 0x0F                 # the game's packer zero-extends these five byte cells
    out = bytearray()
    for i, g in enumerate(reversed(groups)):
        out.append(g | (0x80 if i < len(groups) - 1 else 0))
    return bytes(out)


def decode_cells(buf, start, end):
    src, cells = start, []
    while src < end:
        b = buf[src]
        src += 1
        c = -1 if b & 0x40 else 0
        while True:
            c = (c << 7) | (b & 0x7F)
            if not b & 0x80:
                break
            b = buf[src]
            src += 1
        cells.append(c & 0xFFFFFFFF)
    return cells


class Amx:
    def __init__(self, data):
        self.raw = bytes(data)
        self.h = dict(zip(HDR_FIELDS, struct.unpack_from(HDR, data, 0)))
        h = self.h
        if h["magic"] != 0xF1E0 or not h["flags"] & 4:
            raise ValueError("not a compact AMX")
        self.pre = bytes(data[struct.calcsize(HDR):h["cod"]])      # tables between header and code
        cells = decode_cells(data, h["cod"], h["size"])
        ncode = (h["dat"] - h["cod"]) // 4
        self.code, self.data = cells[:ncode], cells[ncode:]
        self.tail = bytes(data[h["size"]:])
        self.natives = []
        for i in range((h["libs"] - h["natives"]) // h["defsize"]):
            _, nm = struct.unpack_from("<II", data, h["natives"] + i * h["defsize"])
            self.natives.append(self._cstr(nm))
        self.publics = []
        for i in range((h["natives"] - h["publics"]) // h["defsize"]):
            addr, nm = struct.unpack_from("<II", data, h["publics"] + i * h["defsize"])
            self.publics.append((self._cstr(nm), addr))

    def _cstr(self, off):
        return self.raw[off:self.raw.index(b"\0", off)].decode("latin1")

    def to_bytes(self):
        h = dict(self.h)
        body = b"".join(encode_cell(c) for c in self.code + self.data)
        old_total = (self.h["hea"] - self.h["cod"]) // 4
        h["dat"] = self.h["cod"] + len(self.code) * 4
        h["hea"] = h["dat"] + len(self.data) * 4
        h["stp"] = self.h["stp"] + (h["hea"] - self.h["hea"])
        h["size"] = self.h["cod"] + len(body) + len(self.tail)
        head = struct.pack(HDR, *[h[k] for k in HDR_FIELDS])
        return head + self.pre + body + self.tail

    def native_name(self, i):
        return self.natives[i] if 0 <= i < len(self.natives) else f"native#{i}"

    def disasm(self):
        """Yield (cell_index, opname, operands) walking the code linearly."""
        i, n = 0, len(self.code)
        while i < n:
            opn = OPS[self.code[i]] if self.code[i] < len(OPS) else f"?{self.code[i]}"
            if opn == "CASETBL":
                cnt = self.code[i + 1]
                ops = self.code[i + 1:i + 3 + 2 * cnt]
            else:
                ops = self.code[i + 1:i + 1 + NOPERANDS.get(opn, 0)]
            yield i, opn, ops
            i += 1 + len(ops)

    def string_at(self, data_off):
        """Unpacked string stored one char per cell at byte offset data_off of the data section."""
        i, out = data_off // 4, []
        while i < len(self.data) and self.data[i]:
            out.append(chr(self.data[i] & 0xFF))
            i += 1
        return "".join(out)
