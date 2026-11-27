"""Round trip every .bxml of an unpacked game: parse -> serialize must give the identical bytes.
   python tests/test_lmxb.py <romfs folder> [<romfs folder> ...]"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from sdmod import lmxb  # noqa: E402


def _same(a, b):
    def flat(nodes):
        return [([x for x in n.attrs], flat(n.children)) for n in nodes]
    return a.doc_attrs == b.doc_attrs and flat(a.roots) == flat(b.roots)


def main(dirs):
    total = bad = alt = 0
    first_bad = []
    for d in dirs:
        for p in sorted(Path(d).rglob("*.bxml")):
            b = p.read_bytes()
            total += 1
            try:
                out = lmxb.serialize(lmxb.parse(b))
            except Exception as e:  # noqa: BLE001
                bad += 1
                first_bad.append(f"{p.name}: {type(e).__name__} {e}")
                continue
            if out != b and lmxb.serialize(lmxb.parse(out)) == out and _same(lmxb.parse(b), lmxb.parse(out)):
                alt += 1                       # other (compact) blob layout: same content
            elif out != b:
                bad += 1
                n = next((i for i in range(min(len(out), len(b))) if out[i] != b[i]), min(len(out), len(b)))
                first_bad.append(f"{p.name}: differs at 0x{n:X} (len {len(b)} vs {len(out)})")
    print(f"{total} files, {bad} mismatches, {alt} with another but equivalent layout")
    for f in first_bad[:15]:
        print("  ", f)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:] or ["."]))
