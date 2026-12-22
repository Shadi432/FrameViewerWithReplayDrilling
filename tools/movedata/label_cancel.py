"""Label a move's cancels in its character's move file, by answering questions (no JSON to type).

    python tools/movedata/label_cancel.py --character Elphelt --move 214S

It asks what cancels the move (type the input you press: "S", "236P", "5K", or a class: special, super, jump, dash),
then, on hit, on block and on whiff in turn, the first frame of the move it can cancel on (Enter if it can't) and the
last, and writes the line. Then the next cancel out of the same move, until you press Enter.

The input decides what the cancel is: during a move with follow-ups (a rekka), a button is its follow-up ("S" during
214S is 214S~S, not c.S), else it's the move of its own with that input ("236P", "5P"). Move names come from the
character's notation list (tools/companion/data/notation, made once per game: make_notation.py).

Answers can also be given as flags, for scripts: --input S --hit 13-43 --block 13-43.
"""
import argparse
import difflib
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
import movefile  # noqa: E402

NOTATION_DIR = HERE.parent / "companion" / "data" / "notation"


class Stop(Exception):
    pass


def load_notation(character, folder=NOTATION_DIR):
    path = Path(folder) / f"{character}.json"
    if not path.is_file():
        raise Stop(f"No move list for {character} ({path}). It's made once per game from Dustloop's data:\n"
                   f"    python tools/movedata/make_notation.py {character}")
    return json.loads(path.read_text(encoding="utf-8"))["moves"]


def resolve(move, typed, notation, ask):
    """what pressing `typed` during `move` is: (notation or class, explanation). ask(question, options) picks one."""
    t = typed.strip()
    names = {m["notation"] for m in notation}
    if not t:
        raise Stop("nothing typed")
    if t in movefile.CLASSES:
        return t, f"any {t}" if t != "5S" else "c.S or f.S (the game picks by distance)"
    # a follow-up of this move (a rekka): the button pressed during it
    follow = f"{move}~{t.lstrip('~')}"
    if follow in names:
        return follow, f"{follow}, the follow-up out of {move} (input {t.lstrip('~')})"
    if t in names:
        return t, t
    if t == "S":  # a standing S is c.S or f.S, by distance
        choice = ask("S is c.S or f.S: which one cancels it? (5S: either)", ["c.S", "f.S", "5S"])
        return choice, choice if choice != "5S" else "c.S or f.S (the game picks by distance)"
    if re.fullmatch(r"[PKHD]", t) and f"5{t}" in names:
        return f"5{t}", f"5{t}"
    close = difflib.get_close_matches(t, sorted(names) + list(movefile.CLASSES), n=5)
    raise Stop(f'"{t}" isn\'t one of the moves{": " + ", ".join(close) if close else ""}')


def parse_window(text):
    """"13 43" / "13-43" / "13,43" -> {"first", "last"}; "" -> None"""
    t = text.strip()
    if not t:
        return None
    m = re.fullmatch(r"(\d+)\s*[-, ]\s*(\d+)", t) or re.fullmatch(r"(\d+)", t)
    if not m:
        raise ValueError('two frame numbers, like "13 43" (or one, if it\'s a single frame)')
    first = int(m.group(1))
    last = int(m.group(2)) if m.lastindex == 2 else first
    if not 1 <= first <= last:
        raise ValueError("the first frame is 1 or more, and not after the last")
    return {"first": first, "last": last}


def ask_frame(read, out, question, at_least=1):
    """a frame number from the person, asked again until it is one (at least `at_least`); None for Enter"""
    while True:
        t = read(question).strip()
        if not t:
            return None
        if t.isdigit() and int(t) >= at_least:
            return int(t)
        out(f"  a frame number, {at_least} or more")


def main(argv=None, read=input, out=print):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--character", required=True)
    ap.add_argument("--move", required=True, help="the move being cancelled, e.g. 214S")
    ap.add_argument("--input", help="what's pressed to cancel it (else asked)")
    for ctx in movefile.CONTEXTS:
        ap.add_argument(f"--{ctx}", help=f'frames on {ctx}, e.g. "13-43"; "-" for none (else asked)')
    ap.add_argument("--moves-dir", type=Path, default=None, help=argparse.SUPPRESS)
    ap.add_argument("--notation-dir", type=Path, default=NOTATION_DIR, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)

    def ask(question, options):
        while True:
            got = read(f"{question} [{' / '.join(options)}] ").strip()
            if got in options:
                return got
            out(f"  one of: {', '.join(options)}")

    try:
        notation = load_notation(a.character, a.notation_dir)
        names = {m["notation"] for m in notation}
        path = movefile.path_for(a.character, a.moves_dir)
        try:
            data = movefile.load(path)
        except movefile.MoveFileError as e:
            raise Stop(f"fix the move file first: {e}")
        if data is None:
            raise Stop(f"no move file for {a.character} yet: python tools/movedata/seed_moves.py {a.character} --blank")
        if a.move not in names and a.move not in data["moves"]:
            close = difflib.get_close_matches(a.move, sorted(names), n=5)
            raise Stop(f'"{a.move}" isn\'t one of {a.character}\'s moves{": " + ", ".join(close) if close else ""}')
        moves = data["moves"]
        entry = moves.setdefault(a.move, {"input": movefile.input_for_name(a.move), "cancels": []})
        if not entry.get("input"):
            entry["input"] = read(f"{a.move} isn't in the move file yet: its input in Eddienput (e.g. 2 1 4+S): ").strip()
        scripted = a.input is not None
        while True:
            typed = a.input if scripted else read(f"\nWhat cancels {a.move}? Press-input (e.g. S, 236P, 5K) or special / super / jump / dash; Enter to finish: ")
            if not typed.strip():
                break
            try:
                into, said = resolve(a.move, typed, notation, ask)
            except Stop as e:
                if scripted:
                    raise
                out(f"  {e}")
                continue
            out(f"  {a.move} -> {said}")
            # the cancelling move is in the file too, with the input that's pressed for it
            if into not in moves and into not in movefile.CLASSES:
                follow = [m for m in notation if m["notation"] == into and m.get("follow_up_of")]
                moves[into] = {"input": typed.strip().lstrip("~") if follow else movefile.input_for_name(into) or typed.strip(), "cancels": []}
                if follow:
                    moves[into]["notes"] = f"follow-up out of {follow[0]['follow_up_of']} (input: what's pressed after it)"
            line = {"into": into}
            for ctx in movefile.CONTEXTS:
                given = getattr(a, ctx)
                if given is not None:  # a flag: "13-43", or "-" for none
                    try:
                        w = parse_window("" if given == "-" else given)
                    except ValueError as e:
                        raise Stop(f"--{ctx}: {e}")
                else:  # asked: the first frame, then the last
                    first = ask_frame(read, out, f"  On {ctx}: the first frame of {a.move} it can cancel on (Enter if it can't): ")
                    w = None
                    if first is not None:
                        last = None
                        while last is None:
                            last = ask_frame(read, out, f"  On {ctx}: the last frame: ", at_least=first)
                        w = {"first": first, "last": last}
                if w:
                    line[ctx] = w
            if len(line) == 1:
                out("  no frames on hit, block or whiff: nothing written")
            else:
                cancels = entry.setdefault("cancels", [])
                old = next((c for c in cancels if c.get("into") == into), None)
                if old is not None:
                    out(f"  replacing {json.dumps(old)}")
                    cancels[cancels.index(old)] = line
                else:
                    cancels.append(line)
                path.write_text(movefile.dumps(data), encoding="utf-8")
                out(f"  written: {json.dumps(line)}")
            if scripted:
                break
        errors, _ = movefile.check(data, sorted(names))
        for e in errors:
            out(f"  check: {e}")
        return 1 if errors else 0
    except Stop as e:
        out(str(e))
        return 1


if __name__ == "__main__":
    sys.exit(main())
