"""Check a character's frame data against Dustloop, and against the last shipped data (developer tool).

    python tools/movedata/report.py Johnny [--library "<Win64>\\StriveFrameViewer_library"] [--ship]

Reads <library>/movedata/<Character>.json (written by the game when you press M) and prints, per move, the frame
viewer's numbers next to Dustloop's startup, active, recovery, on-block and on-hit, marking every difference with
"<<". A difference can be Dustloop out of date, a move that came out as another move (its "action" says what it
came out as), or something to look at in game. Then:
  - changes since the shipped data (tools/companion/data/movedata): after a patch, what moved;
  - where the measurer's own count disagrees with the frame viewer (one of the two misreads the move);
  - cancel windows, if the plan tried follow-ups (make_plan.py --cancels);
  - what to check by hand (supers, throws, anything flagged).

--ship copies the file to tools/companion/data/movedata/<Character>.json: the checked data the app uses. Commit it.
Re-run make_plan.py, M in game, and this after each patch.
"""
import argparse
import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "companion"))
sys.path.insert(0, str(HERE))
from names import DUSTLOOP_NAME, Names, expand  # noqa: E402
from make_plan import CHARA, DEFAULT_LIBRARY  # noqa: E402

SHIP_DIR = HERE.parent / "companion" / "data" / "movedata"


def first_int(text):
    m = re.search(r"[-+]?\d+", str(text or ""))
    return int(m.group(0)) if m else None


def viewer(m):
    """a context's frame data: the frame viewer's numbers, else the measurer's own (older files), else None"""
    if not m.get("valid"):
        return None
    fv = m.get("frame_viewer")
    if fv:
        acts = fv.get("active", [])
        active = "".join(f"{a}({g})" for a, g in acts[:-1]) + (str(acts[-1][0]) if acts else "")
        return {"startup": fv.get("startup"), "active": active, "recovery": fv.get("recovery"),
                "advantage": fv.get("advantage"), "from": "frame viewer"}
    active = "+".join(str(a[1] - a[0] + 1) for a in m.get("active", []))
    return {"startup": m.get("startup"), "active": active, "recovery": m.get("recovery"),
            "advantage": m.get("advantage"), "from": "measurer"}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("character")
    ap.add_argument("--library", type=Path, default=DEFAULT_LIBRARY)
    ap.add_argument("--ship", action="store_true", help="copy the checked file into the app's data")
    args = ap.parse_args()
    src = args.library / "movedata" / f"{args.character}.json"
    data = json.loads(src.read_text(encoding="utf-8"))
    rows = Names().dustloop.get(DUSTLOOP_NAME[CHARA[args.character]], [])
    dl = {}
    for r in rows:
        for inp in expand(r.get("input", "")):
            dl.setdefault(inp, r)
    diffs = 0
    old_style = False
    print(f"{args.character}: {len(data['moves'])} moves measured on {data.get('game_build', '?')}\n")
    print(f"{'move':<12} {'action':<22} {'startup':>12} {'active':>16} {'recovery':>12} {'on block':>12} {'on hit':>12}")
    for name, m in data["moves"].items():
        d = dl.get(name, {})
        hit, block, whiff = m.get("hit", {}), m.get("block", {}), m.get("whiff", {})
        base = viewer(whiff) or viewer(hit) or viewer(block) or {}
        vb, vh = viewer(block), viewer(hit)
        old_style = old_style or base.get("from") == "measurer"
        cells = []
        for label, ours, theirs in (
            ("startup", base.get("startup", "-"), first_int(d.get("startup"))),
            ("active", base.get("active") or "-", d.get("active", "")),
            ("recovery", base.get("recovery", "-"), first_int(d.get("recovery"))),
            ("on block", vb["advantage"] if vb else block.get("note", "-"), first_int(d.get("onBlock"))),
            ("on hit", vh["advantage"] if vh else hit.get("note", "-"), first_int(d.get("onHit"))),
        ):
            same = str(ours) == str(theirs)
            if label == "active":
                same = str(theirs).replace(" ", "").startswith(str(ours))
            cell = f"{ours}/{theirs if theirs not in (None, '') else '?'}"
            if not same and theirs not in (None, "") and ours != "-":  # "-": nothing measured (by hand), not a difference
                cell += " <<"
                diffs += 1
            cells.append(cell)
        action = next((c.get("action") for c in (whiff, hit, block) if c.get("valid")), None) or hit.get("action") or "?"
        print(f"{name:<12} {action:<22} " + " ".join(f"{c:>12}" if i != 1 else f"{c:>16}" for i, c in enumerate(cells)))
    print(f"\n(frame viewer/Dustloop; {diffs} differences marked <<)")
    if old_style:
        print("Some moves have no frame viewer numbers (measured before they were saved): their numbers are the "
              "measurer's own. M again measures them with the frame viewer.")

    # after a patch: what changed since the data the app ships
    shipped_file = SHIP_DIR / src.name
    if shipped_file.is_file() and shipped_file.resolve() != src.resolve():
        shipped = json.loads(shipped_file.read_text(encoding="utf-8"))
        changes = []
        for name, m in data["moves"].items():
            o = shipped.get("moves", {}).get(name)
            if not o:
                changes.append(f"{name}: new")
                continue
            for ctx in ("hit", "block", "whiff"):
                a, b = viewer(o.get(ctx) or {}), viewer(m.get(ctx) or {})
                if a and b:
                    moved = [f"{k} {a[k]} -> {b[k]}" for k in ("startup", "active", "recovery", "advantage") if a[k] != b[k]]
                    if moved:
                        changes.append(f"{name} on {ctx}: " + ", ".join(moved))
        print(f"\nChanges since the shipped data ({shipped.get('game_build', '?')} -> {data.get('game_build', '?')}): "
              + ("none" if not changes else ""))
        for c in changes:
            print("  " + c)

    # the measurer's own count against the frame viewer's: a disagreement means one of them misreads the move
    disagree, offsets = [], {}
    for name, m in data["moves"].items():
        for ctx in ("hit", "block", "whiff"):
            c = m.get(ctx) or {}
            fv = c.get("frame_viewer")
            if not (c.get("valid") and fv):
                continue
            ours = {"startup": c.get("startup"), "recovery": c.get("recovery")}
            if ctx != "whiff" and "advantage" in fv:
                ours["advantage"] = c.get("advantage")
            bad = [(k, fv.get(k), v) for k, v in ours.items() if v is not None and fv.get(k) is not None and v != fv.get(k)]
            if bad:
                disagree.append((name, ctx, bad))
                for k, f, v in bad:
                    offsets.setdefault((ctx, k), set()).add(v - f)
    if disagree:
        print("\nThe measurer counts differently from the frame viewer (the saved numbers are the frame viewer's):")
        # the same offset on every move is the measurer's own counting, not something about the moves: say it once
        uniform = {key for key, offs in offsets.items() if len(offs) == 1 and
                   sum(1 for _, c, b in disagree for k, _, _ in b if (c, k) == key) > 2}
        for ctx, k in sorted(uniform):
            off = next(iter(offsets[(ctx, k)]))
            n = sum(1 for _, c, b in disagree for kk, _, _ in b if (c, kk) == (ctx, k))
            print(f"  {k} on {ctx}: the measurer's count is {off:+d} on all {n} moves (its own counting; nothing to look at)")
        for name, ctx, bad in disagree:
            rest = [f"{k} {f} (measurer {v})" for k, f, v in bad if (ctx, k) not in uniform]
            if rest:
                print(f"  {name} on {ctx}: " + ", ".join(rest) + "  <- look at this in game")

    windows = [(name, ctx, m.get(ctx, {}).get("cancels") or {}) for name, m in data["moves"].items() for ctx in ("hit", "block", "whiff")]
    if any(c for _, _, c in windows):
        print("\nCancel windows (frames the follow-up can start on, counting the press as 1):")
        for name, ctx, c in windows:
            if c:
                print(f"  {name} on {ctx}: " + ", ".join(f"{k} {w['first']}-{w['last']} ({w['action']})" for k, w in sorted(c.items())))
    # what the measurer leaves to you: supers and throws (from the plan) and anything flagged "manual"
    plan_file = args.library / "movedata" / f"plan_{args.character}.json"
    by_hand = []
    try:
        by_hand += [f"{m['name']}: {m.get('why', '')}" for m in json.loads(plan_file.read_text(encoding="utf-8")).get("manual", [])]
    except (OSError, ValueError):
        pass
    for name, m in data["moves"].items():
        why = {ctx: (m.get(ctx) or {}).get("manual") for ctx in ("hit", "block", "whiff")}
        if len(set(why.values())) == 1 and why["hit"]:
            by_hand.append(f"{name}: {why['hit']}")
            continue
        for ctx, w in why.items():
            if w:
                by_hand.append(f"{name} on {ctx}: {w}")
    if by_hand:
        print("\nCheck by hand (not measured):")
        for line in by_hand:
            print("  " + line)
    if args.ship:
        SHIP_DIR.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, SHIP_DIR / src.name)
        print(f"\nShipped to {SHIP_DIR / src.name}")


if __name__ == "__main__":
    main()
