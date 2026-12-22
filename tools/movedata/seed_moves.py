"""Start or extend a character's move file (tools/companion/data/moves/<Character>.json) from the measurer's results.

    python tools/movedata/seed_moves.py Johnny [--library "<Win64>\\StriveFrameViewer_library"]
    python tools/movedata/seed_moves.py Elphelt --blank

--blank starts from the character's move list instead (Dustloop's, as make_plan.py reads it): every ground normal,
special, follow-up, super and throw with its input and no cancels, for labelling by hand before anything is measured.

Every measured move not in the file yet is added with its cancels as draft lines ("draft": true), and the plan's
by-hand moves (supers, throws) with a "test" note. Moves already in the file are left exactly as they are, so it's
safe to run again after measuring more. Then edit the file by hand while testing in game (movefile.py explains the
layout), and run check_moves.py to see what's wrong or still to do.
"""
import argparse
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
import movefile  # noqa: E402
from make_plan import DEFAULT_LIBRARY, make  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("character")
    ap.add_argument("--library", type=Path, default=DEFAULT_LIBRARY)
    ap.add_argument("--blank", action="store_true", help="from the move list, no measurement: inputs only, no cancels")
    ap.add_argument("--moves-dir", type=Path, default=None, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    path = movefile.path_for(a.character, a.moves_dir)
    if a.blank:
        with tempfile.TemporaryDirectory() as tmp:
            got = make(a.character, Path(tmp), cancels=True)
            if not got:
                sys.exit(f"no move list for {a.character} (Dustloop data)")
            plan = json.loads(got[0].read_text(encoding="utf-8"))
        try:
            existing = movefile.load(path)
        except movefile.MoveFileError as e:
            sys.exit(f"fix the move file first: {e}")
        data, added = movefile.blank(a.character, plan, existing)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(movefile.dumps(data), encoding="utf-8")
        print(f"{path}: {len(added)} move(s) added{': ' + ', '.join(added) if added else ''}")
        return
    md = a.library / "movedata"
    try:
        measured = json.loads((md / f"{a.character}.json").read_text(encoding="utf-8"))
    except OSError:
        sys.exit(f"no measurement: {md / (a.character + '.json')} (measure the character first: make_plan.py, then M in game)")
    try:
        plan = json.loads((md / f"plan_{a.character}.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        plan = None
    try:
        existing = movefile.load(path)
    except movefile.MoveFileError as e:
        sys.exit(f"fix the move file first: {e}")
    data, added = movefile.seed(a.character, measured, plan, existing)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(movefile.dumps(data), encoding="utf-8")
    kept = len(data["moves"]) - len(added)
    print(f"{path}: {len(added)} move(s) added{': ' + ', '.join(added) if added else ''}"
          + (f"; {kept} kept as they were" if existing else ""))


if __name__ == "__main__":
    main()
