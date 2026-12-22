"""Write each character's list of valid move notations (tools/companion/data/notation/<Character>.json), once per game.

    python tools/movedata/make_notation.py            (every character)
    python tools/movedata/make_notation.py Elphelt

The lists are constants: what the tools accept as a move name ("5P", "236S", "214S~S", "c.S", "j.H", "6D or 4D").
They come from Dustloop's move data, pulled once into tools/companion/data/dustloop. Run this when that data is
pulled again (a new character, a patch that renames moves), and commit the result. Porting to another game: pull that
game's move data the same way and point this script at it; the tools only read the lists.

Each move: its notation, Dustloop's name and type, and for a follow-up (a rekka: 214S~S, 214S~P~K) the move it comes
out of. Back throw (4D) is added where the character has "6D or 4D".
"""
import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
from names import Names, expand  # noqa: E402
from make_plan import CHARA  # noqa: E402

OUT = HERE.parent / "companion" / "data" / "notation"
SOURCE = "Dustloop move data (tools/companion/data/dustloop/MoveData_GGST.json)"


def notation_list(names, character):
    """{"character", "source", "moves": [{"notation", "name", "type", "follow_up_of"?}]}, or None without data"""
    rows = names.moves(CHARA[character])
    if not rows:
        return None
    moves, seen = [], set()
    for r in rows:
        for n in expand(r["input"]):
            if n in seen:
                continue
            seen.add(n)
            m = {"notation": n, "name": r["name"], "type": r["type"]}
            if "~" in n:
                m["follow_up_of"] = n.rsplit("~", 1)[0]
            moves.append(m)
    if "6D or 4D" in seen and "4D" not in seen:
        moves.append({"notation": "4D", "name": "Back throw", "type": "other"})
    return {"character": character, "source": SOURCE, "moves": moves}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("character", nargs="?", help="one character (default: all)")
    ap.add_argument("--out", type=Path, default=OUT, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    chars = [a.character] if a.character else sorted(CHARA)
    if a.character and a.character not in CHARA:
        sys.exit(f"unknown character {a.character} (one of: {', '.join(sorted(CHARA))})")
    names = Names()
    a.out.mkdir(parents=True, exist_ok=True)
    for ch in chars:
        data = notation_list(names, ch)
        if data is None:
            print(f"{ch}: no Dustloop data, skipped")
            continue
        path = a.out / f"{ch}.json"
        lines = ",\n".join(f"    {json.dumps(m, ensure_ascii=False)}" for m in data["moves"])
        path.write_text(f'{{\n  "character": {json.dumps(ch)},\n  "source": {json.dumps(data["source"])},\n'
                        f'  "moves": [\n{lines}\n  ]\n}}\n', encoding="utf-8")
        print(f"{path}: {len(data['moves'])} moves")


if __name__ == "__main__":
    main()
