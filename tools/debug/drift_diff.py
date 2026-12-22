"""Read a drift dump and say where things first differ.

    python tools/debug/drift_diff.py "<library>/debug/drift_20261219_204612_20261219_202831_78bf5e.csv"

A drift dump (written by the mod when a rep drifts; docs/DEBUGGING.md) holds this rep up to the drift and the whole
previous rep, with the recorded state, action time and position next to this rep's frames. This prints:
  - the first frame where this rep differs from the recording (state, action time, position), and every field of
    this rep's and the previous rep's row at that frame side by side;
  - the first frame and fields where this rep differs from the previous rep (the same inputs should give the same
    frames: a difference is state the rebuild doesn't reset, or input timing).
"""
import csv
import sys
from pathlib import Path

SKIP = {"rep", "frame"}


def load(path):
    lines = Path(path).read_text(encoding="utf-8").splitlines()
    head = [l[2:] for l in lines if l.startswith("# ")]
    rows = list(csv.DictReader(l for l in lines if not l.startswith("#")))
    this = {int(r["frame"]): r for r in rows if r["rep"] == "this"}
    prev = {int(r["frame"]): r for r in rows if r["rep"] == "previous"}
    return head, this, prev


def first_recording_difference(this):
    for f in sorted(this):
        r = this[f]
        for k in ("you", "opp"):
            if not r[f"{k}_rec_state"]:
                continue
            got = (r[f"{k}_state"], r[f"{k}_action_time"], r[f"{k}_pos_x"])
            want = (r[f"{k}_rec_state"], r[f"{k}_rec_action_time"], r[f"{k}_rec_pos_x"])
            if got != want:
                return f, k, got, want
    return None


def first_rep_difference(this, prev):
    for f in sorted(set(this) & set(prev)):
        fields = [c for c in this[f] if c not in SKIP and not c.endswith(("_rec_state", "_rec_action_time", "_rec_pos_x"))
                  and this[f][c] != prev[f][c]]
        # a raw position differing while the stage-relative one matches is just another camera shift (docs/DEBUGGING.md)
        fields = [c for c in fields if not (c.endswith("_pos_x_raw") and c[:-4] not in fields)]
        if fields:
            return f, fields
    return None


def main(argv=None):
    args = argv if argv is not None else sys.argv[1:]
    if len(args) != 1:
        sys.exit(__doc__)
    head, this, prev = load(args[0])
    for h in head:
        print(h)
    print()
    rec = first_recording_difference(this)
    if rec:
        f, k, got, want = rec
        who = "you" if k == "you" else "the opponent"
        print(f"First difference from the recording: frame {f}, {who}: state/time/x {got} (recorded {want})")
    else:
        print("This rep matches the recording on every frame in the dump.")
    if not prev:
        print("No previous rep in the dump (the first rep after loading).")
        return 0
    diff = first_rep_difference(this, prev)
    if not diff:
        print("This rep and the previous one are the same on every frame they share.")
        return 0
    f, fields = diff
    print(f"\nFirst difference from the previous rep: frame {f}, in {len(fields)} field(s):")
    width = max(len(c) for c in fields)
    for c in fields:
        print(f"  {c:<{width}}  this {this[f][c]:<14} previous {prev[f][c]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
