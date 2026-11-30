"""Generates the "Keep Sub Unlocks" store mod: the game stops locking submarines again because of your level.

At every start the title screen walks the level rewards (bxml/reward_data.bxml: a submarine at levels 4, 7 ... 99) and sets each
submarine's unlock flag to "reward level <= your level". A submarine you unlocked with the save editor below that level is locked
again. The same small function (it sets one submarine's flag) is in mode_title, mode_periscope and mode_peri_result:

    original                          patched
    load.s.pri  current_flag          load.s.pri  lock          ; 1 = lock it, 0 = unlock it
    push.pri                          jnz         end           ; never lock
    load.s.pri  lock                  load.s.pri  current_flag
    not                               jnz         end           ; already unlocked: nothing to do
    pop.alt                           nop
    jeq         end                   (then the game's own unlock code runs, as before)

Only those 9 code cells change (script patch "replace_code"); the scripts themselves are not shipped.

  python tools/gen_unlock_mod.py
"""
import json
import shutil
import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod.amxfile import OP  # noqa: E402
import gen_store_mods as g  # noqa: E402

END = 524            # jeq operand in the game (relative to the jeq): the end of the function
FIND = [OP["LOAD_S_PRI"], -392, OP["PUSH_PRI"], OP["LOAD_S_PRI"], 16, OP["NOT"], OP["POP_ALT"], OP["JEQ"], END]
# the jumps are relative to their own opcode: jeq was at cell 7 (byte 28), the new jnz are at bytes 8 and 24
WITH = [OP["LOAD_S_PRI"], 16, OP["JNZ"], END + 28 - 8, OP["LOAD_S_PRI"], -392, OP["JNZ"], END + 28 - 24, OP["NOP"]]


def main():
    out = ROOT / "store" / "src" / "keep-sub-unlocks"
    shutil.rmtree(out, ignore_errors=True)
    (out / "patches").mkdir(parents=True)
    patch = {"file": "amx/mode_*.amx", "kind": "amx",
             "ops": [{"replace_code": {"find": FIND, "with": WITH}, "optional": True}]}
    (out / "patches" / "keep_unlocks.json").write_text(json.dumps(patch, indent=2) + "\n", encoding="utf-8")
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "keep-sub-unlocks", "name": "Keep Sub Unlocks", "version": "1.0.0", "author": "Dizcat",
        "description": "The game re-locks every submarine above your level each time it starts. With this mod a submarine stays unlocked: "
                       "unlock it with Dizcat's Save Editor (Submarines) and use it even at level 1. Locks nothing, unlocks nothing by itself.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["subs", "unlock"], "icon": 25}, indent=2) + "\n", encoding="utf-8")
    prev = Image.new("RGB", (128, 64))
    d = ImageDraw.Draw(prev)
    for y in range(64):
        d.line([0, y, 128, y], fill=(int(24 + y * 0.5), int(10 + y * 0.3), int(56 + y * 0.9)))
    d.rounded_rectangle([14, 14, 46, 42], radius=4, fill=g.GOLD, outline=(120, 80, 10))       # an open padlock
    d.arc([18, 0, 42, 26], 180, 330, fill=(220, 220, 235), width=5)
    d.ellipse([27, 22, 33, 28], fill=(90, 50, 10))
    d.rectangle([29, 27, 31, 35], fill=(90, 50, 10))
    d.text((56, 10), "KEEP SUB", font=g.font(11), fill=(244, 238, 255))
    d.text((56, 24), "UNLOCKS", font=g.font(11), fill=g.PURPLE)
    d.text((8, 50), "level 1, any submarine", font=g.font(8, False), fill=(190, 150, 255))
    prev.paste(Image.new("RGB", (128, 1), g.PURPLE), (0, 63))
    prev.save(out / "preview.png")
    print(out)


if __name__ == "__main__":
    main()
