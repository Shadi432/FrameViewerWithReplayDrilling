"""Check a character's move file (tools/companion/data/moves/<Character>.json) and list what sticks out.

    python tools/movedata/check_moves.py Johnny [--library "<Win64>\\StriveFrameViewer_library"]
    python tools/movedata/check_moves.py --all

Errors (the app can't use these): JSON mistakes with their line, unknown fields (typos), inputs that aren't Eddienput,
windows that aren't {"first", "last"}, follow-ups that aren't the character's moves (its notation list,
tools/companion/data/notation: make_notation.py).
To look at: draft lines not tested yet, moves still to test by hand, windows that differ from the latest
measurement, and moves the measurer's plan has that the file doesn't. Exits 1 if there are errors.
"""
import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
import movefile  # noqa: E402
from make_plan import DEFAULT_LIBRARY  # noqa: E402
from label_cancel import NOTATION_DIR, Stop, load_notation  # noqa: E402


def known_moves(character):
    """the character's move notations (data/notation, made once per game); Stop if there's no list"""
    return [m["notation"] for m in load_notation(character, NOTATION_DIR)] + ["6D"]


def check_one(character, library, moves_dir):
    path = movefile.path_for(character, moves_dir)
    try:
        data = movefile.load(path)
    except movefile.MoveFileError as e:
        return [str(e)], []
    if data is None:
        return [], [f"no move file yet ({path}): seed_moves.py {character} starts one"]
    md = library / "movedata"
    measured = plan = None
    try:
        measured = json.loads((md / f"{character}.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        pass
    try:
        plan = json.loads((md / f"plan_{character}.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        pass
    expected = [m["name"] for m in (plan or {}).get("moves", [])] + [m["name"] for m in (plan or {}).get("manual", [])]
    try:
        known = known_moves(character)
    except Stop as e:
        return [str(e)], []
    return movefile.check(data, known, measured, expected)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("character", nargs="?")
    ap.add_argument("--all", action="store_true", help="every move file")
    ap.add_argument("--library", type=Path, default=DEFAULT_LIBRARY)
    ap.add_argument("--moves-dir", type=Path, default=None, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    if a.all:
        chars = sorted(p.stem for p in (a.moves_dir or movefile.MOVES_DIR).glob("*.json"))
    elif a.character:
        chars = [a.character]
    else:
        ap.error("name a character, or --all")
    failed = False
    for ch in chars:
        errors, notes = check_one(ch, a.library, a.moves_dir)
        print(f"== {ch}: {len(errors)} error(s), {len(notes)} to look at")
        for e in errors:
            print(f"  ERROR {e}")
        for n in notes:
            print(f"  - {n}")
        failed = failed or bool(errors)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
