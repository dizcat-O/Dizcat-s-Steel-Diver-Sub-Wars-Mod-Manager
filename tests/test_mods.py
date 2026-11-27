"""Build the example mods against an unpacked game and check that exactly the intended values changed.
   python tests/test_mods.py <update romfs> <base romfs>"""
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import lmxb, package  # noqa: E402


def attrs(node):
    return {n: lmxb.decode_value(t, v) for t, n, v in node.attrs}


def main(romfs):
    fails = 0

    def check(name, cond, extra=""):
        nonlocal fails
        print(("ok   " if cond else "FAIL ") + name + (" " + extra if extra and not cond else ""))
        fails += 0 if cond else 1

    # --- rename mod
    mod = package.Mod(ROOT / "examples" / "dizcat-sub-name")
    mod.validate(romfs)
    with tempfile.TemporaryDirectory() as td:
        written = mod.build(romfs, td)
        check("rename: patches all 9 language files", len(written) == 9 and all(w.startswith("text/") for w in written), str(written))
        new = lmxb.parse((Path(td) / "text/US_English.bxml").read_bytes())
        old = lmxb.parse(next(Path(r) / "text/US_English.bxml" for r in romfs if (Path(r) / "text/US_English.bxml").exists()).read_bytes())
        diffs = []
        for a, b in zip(old.roots[0].children, new.roots[0].children):
            if attrs(a) != attrs(b):
                diffs.append((attrs(a)["key"], attrs(a)["text"], attrs(b)["text"]))
        check("rename: exactly 3 strings changed", len(diffs) == 3 and all(d[2] == "Dizcat Sub" for d in diffs), str(diffs))
        check("rename: same number of strings", len(old.roots[0].children) == len(new.roots[0].children))

    # --- stats mod
    mod = package.Mod(ROOT / "examples" / "turbo-garfish")
    mod.validate(romfs)
    with tempfile.TemporaryDirectory() as td:
        mod.build(romfs, td)
        new = attrs(lmxb.parse((Path(td) / "bxml/pscope_ply01_stats.bxml").read_bytes()).roots[0])
        old = attrs(lmxb.parse(next(Path(r) / "bxml/pscope_ply01_stats.bxml" for r in romfs if (Path(r) / "bxml/pscope_ply01_stats.bxml").exists()).read_bytes()).roots[0])
        changed = {k for k in new if new[k] != old[k]}
        check("stats: only the 5 requested values changed", changed == {"torpedoMax", "maxTurn", "aboveAccel", "belowAccel", "diveRate"}, str(changed))
        check("stats: new values", (new["torpedoMax"], new["maxTurn"], new["diveRate"]) == ("15", "10", "10"))

    # --- error handling
    with tempfile.TemporaryDirectory() as td:
        bad = Path(td) / "bad"
        (bad / "patches").mkdir(parents=True)
        (bad / "mod.json").write_text('{"schema":1,"id":"bad","name":"b","version":"1.0.0","author":"a","description":"d"}')
        (bad / "patches" / "p.json").write_text('{"file":"text/US_English.bxml","ops":[{"match":{"tag":"string","key":"does_not_exist"},"set":{"text":"x"}}]}')
        try:
            package.Mod(bad).validate(romfs)
            check("patch matching nothing is rejected", False)
        except package.ModError:
            check("patch matching nothing is rejected", True)
        (bad / "mod.json").write_text('{"schema":1,"id":"Bad ID","name":"b","version":"1.0.0","author":"a","description":"d"}')
        try:
            package.Mod(bad).validate()
            check("bad id is rejected", False)
        except package.ModError:
            check("bad id is rejected", True)

    # --- pack round trip
    with tempfile.TemporaryDirectory() as td:
        out = package.pack(ROOT / "examples" / "turbo-garfish", Path(td) / "t.sdmod")
        m2 = package.Mod(out)
        m2.validate(romfs)
        check("pack: .sdmod reopens and validates", m2.id == "turbo-garfish")
        m2.close()

    print("FAILED" if fails else "ALL PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:] or [str(ROOT.parent / "02_Unpacked/update_0004000E000D7E00/content0/romfs"),
                                    str(ROOT.parent / "02_Unpacked/base_00040000000D7E00/content0/romfs")]))
