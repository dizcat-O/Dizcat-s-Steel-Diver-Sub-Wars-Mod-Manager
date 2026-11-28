"""Disassemble a game .amx:  python amxdis.py file.amx > listing.txt   (strings of the data section are shown next to operands)"""
import sys
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from sdmod.amxfile import Amx, OPS


def listing(a):
    pub = {addr: n for n, addr in a.publics}
    out = []
    for i, op, ops in a.disasm():
        addr = i * 4
        if addr in pub:
            out.append(f"\n; ---- public {pub[addr]}")
        if op == "PROC":
            out.append(f"\n; ---- func_{addr:x}")
        txt = ""
        if op in ("SYSREQ_N", "SYSREQ_C"):
            txt = f"{a.native_name(ops[0])}" + (f" nargs={ops[1] // 4}" if op == "SYSREQ_N" else "")
        elif op == "CALL":
            txt = f"func_{(addr + ops[0]) & 0xffffffff:x}"
        elif ops:
            txt = " ".join(f"{(o if o < 0x80000000 else o - (1 << 32)):d}" for o in ops[:6])
            if op in ("CONST_PRI", "CONST_ALT", "PUSH_C", "PUSH", "CONST") or op.startswith("PUSH") and op.endswith("_C"):
                strs = []
                for o in ops:
                    if o % 4 == 0 and 0 < o < len(a.data) * 4:
                        s = a.string_at(o)
                        if len(s) >= 3 and all(32 <= ord(ch) < 127 for ch in s):
                            strs.append(s)
                if strs:
                    txt += "   ; " + " | ".join(f'"{s}"' for s in strs)
        out.append(f"{addr:6x}: {op.lower():10s} {txt}")
    return "\n".join(out)


if __name__ == "__main__":
    print(listing(Amx(open(sys.argv[1], "rb").read())))
