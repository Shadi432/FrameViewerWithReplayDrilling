"""Write the move measurer's plan for a character (developer tool; StriveFrameData/include/moveprobe.h).

    python tools/movedata/make_plan.py Johnny [--library "<Win64>\\StriveFrameViewer_library"]
    python tools/movedata/make_plan.py --all    (every character Dustloop has data for)
    python tools/movedata/make_plan.py Johnny --moves "5P,c.S,2K,236S,6D or 4D"   (a short test: just these moves)

Reads the character's moves from Dustloop's data (tools/companion/data/dustloop) and writes
<library>/movedata/plan_<Character>.json: every ground normal and special as facing-relative input frames (a
motion's directions one frame each, the last with the button). The mod plays each once on hit, on block and on
whiff and saves the frame viewer's numbers for it (startup, active, recovery, advantage). Supers and throws aren't
measured (long, with effects of their own): the plan lists them under "manual", for checking by hand, and report.py
prints that list. Moves Dustloop still lists but the game no longer has (REMOVED: Wild Assault) are left out. Then,
in training mode with this character on P1 and anyone on P2, both standing still, press M. report.py compares the
results with Dustloop. Re-run after each patch.

Cancels are tested by hand (tools/companion/movefile.py). --cancels also writes follow-ups to try out of each move
(every ground normal, the fastest special and super standing in for special and super cancels, jump, dash, a
special's own follow-ups): hours per character, for a first draft of a move file (seed_moves.py).

Not measured yet: air moves, charged or held inputs (5[D], 214[K], 214]K[), and moves Dustloop writes in words.
"""
import argparse
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
from names import DUSTLOOP_NAME, Names, expand  # noqa: E402

CHARA = {"Sol": 0, "Ky": 1, "May": 2, "Axl": 3, "Chipp": 4, "Potemkin": 5, "Faust": 6, "Millia": 7, "Zato": 8,
         "Ramlethal": 9, "Leo": 10, "Nagoriyuki": 11, "Giovanna": 12, "Anji": 13, "Ino": 14, "Goldlewis": 15,
         "Jack-O": 16, "Happy Chaos": 17, "Baiken": 18, "Testament": 19, "Bridget": 20, "Sin": 21, "Bedman": 22,
         "Asuka": 23, "Johnny": 24, "Elphelt": 25, "ABA": 26, "Slayer": 27, "Dizzy": 28, "Venom": 29, "Unika": 30,
         "Lucy": 31, "Ragna": 34}
# facing-relative RECFLG (as if facing right): up 1, down 2, back 4, forward 8; buttons
DIR = {1: 0x6, 2: 0x2, 3: 0xA, 4: 0x4, 5: 0x0, 6: 0x8, 7: 0x5, 8: 0x1, 9: 0x9}
BTN = {"P": 0x10, "K": 0x20, "S": 0x40, "H": 0x80, "D": 0x100}
DASH = 0x400
# moves Dustloop still lists that are gone from the game (Wild Assault was removed in a patch)
REMOVED = {"236D", "236[D]"}
DEFAULT_LIBRARY = Path(r"C:\Program Files (x86)\Steam\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library")


def recipe(inp):
    """an input -> (kind, frames, distance) or None when it isn't measured (yet)"""
    # throws as players input them (Eddienput "[6] D ]6["): the direction, then the direction + D on the next frame
    if inp in ("6D or 4D", "6D"):
        return "throw", [DIR[6], DIR[6] | BTN["D"]], 70000
    if inp == "4D":
        return "throw", [DIR[4], DIR[4] | BTN["D"]], 70000
    if inp in ("c.S", "f.S"):
        return "normal", [BTN["S"]], 70000 if inp == "c.S" else 260000
    m = re.fullmatch(r"([1-9])?([PKSHD])", inp)
    if m:
        return "normal", [DIR[int(m.group(1) or 5)] | BTN[m.group(2)]], 120000
    m = re.fullmatch(r"([1-9]{2,})([PKSHD])", inp)
    if m:
        digits = [int(c) for c in m.group(1)]
        # a D special ending forward or back (Wild Assault 236D) is a throw inside throw range: measure it from outside
        far = m.group(2) == "D" and digits[-1] in (4, 6)
        return "special", [DIR[d] for d in digits[:-1]] + [DIR[digits[-1]] | BTN[m.group(2)]], 260000 if far else 150000
    return None


def startup(text):
    m = re.match(r"\s*(\d+)", str(text or ""))
    return int(m.group(1)) if m else 999


def make(character, library, only=None, cancels=False):
    """write one character's plan; returns (path, moves, follow-ups, skipped inputs) or None without Dustloop data"""
    chara = CHARA[character]
    names = Names()
    rows = names.dustloop.get(DUSTLOOP_NAME.get(chara, ""), [])
    if not rows:
        return None
    moves, followups, skipped, manual = [], [], [], []
    fastest = {"special": None}
    seen = set()
    for r in rows:
        typ = (r.get("type") or "").lower()
        for inp in expand(r.get("input", "")):
            if inp in seen:
                continue
            seen.add(inp)
            if inp in REMOVED:
                continue
            base, _, tail = inp.partition("~")
            if tail:  # a special's follow-up: tried out of the special
                if recipe(base) and re.fullmatch(r"[PKSHD]", tail):
                    followups.append({"name": inp, "kind": "followup", "frames": [BTN[tail]], "after": base})
                else:
                    skipped.append(inp)
                continue
            got = recipe(inp)
            # a target combo (5HH, 236HH): the button again out of the move
            tc = re.fullmatch(r"(.*?([PKSHD]))\2", inp)
            if not got and tc and recipe(tc.group(1)):
                followups.append({"name": inp, "kind": "followup", "frames": [BTN[tc.group(2)]], "after": tc.group(1)})
                continue
            if not got:
                skipped.append(inp)
                continue
            kind, frames, distance = got
            if typ == "super":  # by hand: long, with effects of their own
                manual.append({"name": inp, "why": "super"})
                continue
            if kind == "throw":  # by hand: a throw's animation makes every try long, and nothing cancels it
                manual.append({"name": inp, "why": "throw"})
                if inp == "6D or 4D":
                    manual.append({"name": "4D", "why": "throw (back throw)"})
                continue
            if not only or inp in only:  # every move stays a follow-up; only the chosen ones are measured
                mv = {"name": inp, "kind": kind, "frames": frames, "distance": distance}
                # a normal's own action (the game's naming rule): a try that comes out as something else (f.S as
                # c.S up close) is made again from further away
                if kind == "normal" and names.normal_actions(inp):
                    mv["actions"] = names.normal_actions(inp)
                moves.append(mv)
            if kind == "normal":
                # c.S and f.S are the same input (the game picks by distance): one follow-up, "5S", for both
                name = "5S" if inp in ("c.S", "f.S") else inp
                if not any(f["name"] == name for f in followups):
                    followups.append({"name": name, "kind": "normal", "frames": frames})
            # the stand-ins for special and super cancels: Dustloop's own specials and supers only (not Wild Assault)
            if kind in fastest and typ == kind and (fastest[kind] is None or startup(r.get("startup")) < fastest[kind][0]):
                fastest[kind] = (startup(r.get("startup")), inp, frames)
    for kind, f in fastest.items():
        if f:
            followups.append({"name": kind, "kind": kind, "frames": f[2], "stands_for": f"{kind} cancels ({f[1]})"})
    followups.append({"name": "jump", "kind": "jump", "frames": [DIR[8]]})
    followups.append({"name": "dash", "kind": "dash", "frames": [DASH]})
    if not cancels:  # frame data only: each move played once per context (cancels are tested by hand: movefile.py)
        followups = []
    plan = {"chara": chara, "character": character, "whiff_distance": 1200000, "moves": moves, "followups": followups,
            "manual": manual}
    out = library / "movedata" / f"plan_{character}.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(plan, indent=1) + "\n", encoding="utf-8")
    return out, len(moves), len(followups), skipped


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("character", nargs="?", help="the character's folder name, e.g. Johnny")
    ap.add_argument("--all", action="store_true", help="every character Dustloop has data for")
    ap.add_argument("--library", type=Path, default=DEFAULT_LIBRARY)
    ap.add_argument("--cancels", action="store_true",
                    help="also try follow-ups for cancel windows (hours per character; cancels are normally tested by hand)")
    ap.add_argument("--moves", help='measure only these moves, comma-separated ("5P,c.S,236S"): a short test run')
    args = ap.parse_args()
    only = {m.strip() for m in args.moves.split(",")} if args.moves else None
    if not args.all and args.character not in CHARA:
        sys.exit(f"name a character ({', '.join(CHARA)}) or use --all")
    for character in (CHARA if args.all else [args.character]):
        got = make(character, args.library, only, args.cancels)
        if not got:
            print(f"{character}: no Dustloop data, no plan")
            continue
        out, n_moves, n_follow, skipped = got
        print(f"{out}: {n_moves} moves, {n_follow} follow-ups")
        if only and n_moves < len(only):
            print("  not found in the move list:", ", ".join(sorted(only - {m["name"] for m in json.loads(out.read_text())["moves"]})))
        if skipped and not args.all:
            print("not measured (air, held or charged inputs, words):", ", ".join(skipped))


if __name__ == "__main__":
    main()
