"""Move files: what each move cancels into, tested by hand (tools/companion/data/moves/<Character>.json).

One file per character, edited by hand and kept in git (git history says who changed what). The combo console and
the timeline read it: a cancel the file doesn't list is refused. Startup, recovery and advantage aren't kept here:
they come from code (the measured data in <library>/movedata, until the frame viewer exports its own numbers).

    {
      "character": "Johnny",
      "moves": {
        "5K": {
          "input": "5+K",
          "cancels": [
            {"into": "2D", "hit": {"first": 9, "last": 14}, "block": {"first": 9, "last": 14}},
            {"into": "special", "hit": {"first": 7, "last": 20}, "block": {"first": 7, "last": 20}, "draft": true}
          ],
          "notes": "c.S out of it only up close"
        },
        "236236S": {"input": "2 3 6 2 3 6+S", "cancels": [], "test": "super: test by hand"}
      }
    }

- "input": the fastest way to get the move out, in Eddienput (one token a frame, "+" for the same frame,
  [X] hold, ]X[ release): "[6] D ]6[" is forward throw.
- "cancels": one line per follow-up. "into" is a move ("2D", "236K", "c.S") or a class: "special", "super",
  "jump", "dash", "5S" (c.S or f.S, the game picks by distance). Each context it works in (hit, block, whiff) gets
  {"first": ..., "last": ...}: the earliest and the latest frame of this move it can cancel on, counted from the
  frame its input completes (that frame is 1). A context left out means it can't cancel there.
- "draft": true marks a line copied from the measurer, not tested yet. Test it, fix it, and delete "draft".
- "test": a note that the move still needs testing by hand (supers, throws, anything the measurer couldn't do).
- "notes": anything a player needs to know that the numbers don't show.

seed() writes a first draft from a measurement; check() lists what's wrong and what sticks out.
"""
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
MOVES_DIR = HERE / "data" / "moves"
CONTEXTS = ("hit", "block", "whiff")
CLASSES = ("special", "super", "jump", "dash", "5S")
MOVE_KEYS = {"input", "cancels", "notes", "test"}
CANCEL_KEYS = {"into", "draft", "notes"} | set(CONTEXTS)

# facing-relative RECFLG (as if facing right), the same as eddie.js / eddie.cpp
UP, DOWN, BACK, FWD = 0x1, 0x2, 0x4, 0x8
DIR_BITS = [0, DOWN | BACK, DOWN, DOWN | FWD, BACK, 0, FWD, UP | BACK, UP, UP | FWD]
BUTTONS = {"P": 0x10, "K": 0x20, "S": 0x40, "H": 0x80, "D": 0x100, "Dash": 0x400, "RC": 0x800}
PAD = {v: k for k, v in enumerate(DIR_BITS) if k and k != 5}


class MoveFileError(ValueError):
    pass


def path_for(character, folder=None):
    return Path(folder or MOVES_DIR) / f"{character}.json"


def load(path):
    """the move file as a dict, or None if there's none; MoveFileError naming the line if it can't be read"""
    path = Path(path)
    if not path.is_file():
        return None
    text = path.read_text(encoding="utf-8")
    try:
        data = json.loads(text)
    except ValueError as e:
        line = getattr(e, "lineno", None)
        raise MoveFileError(f"{path.name}{f' line {line}' if line else ''}: {getattr(e, 'msg', e)}") from None
    if not isinstance(data, dict) or not isinstance(data.get("moves"), dict):
        raise MoveFileError(f'{path.name}: needs {{"character": ..., "moves": {{...}}}}')
    return data


# --- Eddienput (one line, no mixups) -> per-frame RECFLG, as eddie.js toFrames + makeState play it ---

def window(w):
    """a cancel window {"first", "last"}, or None if it isn't one"""
    return w if isinstance(w, dict) and set(w) == {"first", "last"} else None


def eddie_frames(text):
    """frames of facing-relative RECFLG for one line of Eddienput, trailing empty frames dropped; ValueError if a
    token can't be read"""
    tokens = []
    for t in text.split():
        if t[0] == "W":
            if not t[1:].isdigit():
                raise ValueError(f'bad wait "{t}" (use W<frames>)')
            tokens += ["W"] * int(t[1:])
        else:
            tokens.append(t)
    pad, buttons, release_pad, release_buttons = 0, 0, False, 0
    out = []
    for token in tokens:
        frame = []
        for cmd in re.findall(r"\[[^\]]*\]|\][^\[]*\[|[^+]+", token):
            op = "tap"
            if cmd.startswith("["):
                op, cmd = "press", cmd[1:-1]
            elif cmd.startswith("]"):
                op, cmd = "release", cmd[1:-1]
            for b in cmd.split("+"):
                if b == "" or b == "W":
                    continue
                if len(b) == 1 and b in "123456789":
                    frame.append(("pad", int(b), op))
                elif b in BUTTONS:
                    frame.append(("btn", BUTTONS[b], op))
                else:
                    raise ValueError(f'unknown input "{b}" in "{token}" (directions 1-9, buttons P K S H D Dash RC)')
        press_pad = any(k == "pad" and op != "release" for k, _, op in frame)
        press_buttons = 0
        for k, v, op in frame:
            if k == "btn" and op != "release":
                press_buttons |= v
        if release_pad and not press_pad:
            pad, release_pad = 0, False
        drop = release_buttons & ~press_buttons
        buttons &= ~drop
        release_buttons &= ~drop
        for k, v, op in frame:
            if k == "pad":
                pad = 0 if op == "release" else v
                if op == "tap":
                    release_pad = True
                if op == "press":
                    release_pad = False
            else:
                buttons = buttons & ~v if op == "release" else buttons | v
                if op == "tap":
                    release_buttons |= v
                if op == "press":
                    release_buttons &= ~v
        out.append(DIR_BITS[pad] | buttons)
    while out and out[-1] == 0:
        out.pop()
    return out


def eddie_text(frames):
    """facing-relative RECFLG frames -> one line of Eddienput; a throw ([d], [d|D]) as players write it: "[6] D ]6[" """
    if len(frames) == 2 and frames[0] in (FWD, BACK) and frames[1] == frames[0] | BUTTONS["D"]:
        d = PAD[frames[0]]
        return f"[{d}] D ]{d}["
    out = []
    for f in frames:
        parts = [str(PAD[f & 0xF])] if f & 0xF in PAD else []
        parts += [b for b, v in BUTTONS.items() if f & v]
        out.append("+".join(parts) or "W1")
    return " ".join(out)


def input_for_name(name):
    """a move name -> the obvious Eddienput for it, or "" ("236236S" -> "2 3 6 2 3 6+S", "c.S" -> "S")"""
    if name in ("6D or 4D", "6D"):
        return "[6] D ]6["
    if name == "4D":
        return "[4] D ]4["
    if name in ("c.S", "f.S"):
        return "S"
    m = re.fullmatch(r"([1-9]*)([PKSHD])", name)
    if not m:
        return ""
    digits = [d for d in m.group(1) if d != "5"] if len(m.group(1)) == 1 else list(m.group(1))
    return " ".join(digits[:-1] + ["+".join(digits[-1:] + [m.group(2)])]) if digits else m.group(2)


# --- the first draft, from the measurer's results ---

def seed(character, measured, plan=None, existing=None):
    """a move file with every measured move's cancels as draft lines, and the plan's by-hand moves with a "test"
    note. Moves already in `existing` are kept exactly as they are (only new moves are added). Returns (data, added)."""
    data = existing or {"character": character, "moves": {}}
    data.setdefault("character", character)
    moves = data.setdefault("moves", {})
    added = []
    for name, m in (measured or {}).get("moves", {}).items():
        if name in moves:
            continue
        lines = {}
        for ctx in CONTEXTS:
            c = m.get(ctx) or {}
            if not c.get("valid"):
                continue
            for into, w in (c.get("cancels") or {}).items():
                lines.setdefault(into, {"into": into})[ctx] = {"first": w["first"], "last": w["last"]}
        # the name's own input where it has an obvious one (an older measurement may have played it another way)
        entry = {"input": input_for_name(name) or (eddie_text(m["frames"]) if m.get("frames") else ""),
                 "cancels": [dict(v, draft=True) for v in lines.values()]}
        why = sorted({(m.get(ctx) or {}).get("manual", "") for ctx in CONTEXTS} - {""})
        bad = [f"{ctx}: {(m.get(ctx) or {}).get('note', 'not measured')}" for ctx in CONTEXTS if not (m.get(ctx) or {}).get("valid")]
        if why or bad:
            entry["test"] = "; ".join(why + bad)
        moves[name] = entry
        added.append(name)
    for item in (plan or {}).get("manual", []):
        name = item["name"]
        if name in moves:
            if name in added:  # measured too, but it's to be tested by hand
                why = f"{item.get('why', 'by hand')}: test by hand"
                moves[name]["test"] = "; ".join(x for x in (why, moves[name].get("test")) if x)
            continue
        moves[name] = {"input": input_for_name(name), "cancels": [], "test": f"{item.get('why', 'by hand')}: test by hand"}
        added.append(name)
    return data, added


def blank(character, plan, existing=None):
    """a move file with every move in a plan (make_plan.make with cancels: moves, follow-ups such as 236HH, supers and
    throws) and its input, no cancels: for labelling by hand before anything is measured. Moves already in `existing`
    are kept as they are. Returns (data, added)."""
    data = existing or {"character": character, "moves": {}}
    data.setdefault("character", character)
    moves = data.setdefault("moves", {})
    added = []
    for m in plan.get("moves", []) + [f for f in plan.get("followups", []) if f.get("kind") == "followup"]:
        name = m["name"]
        if name in moves:
            continue
        entry = {"input": input_for_name(name) or eddie_text(m["frames"]), "cancels": []}
        if m.get("after"):
            entry["notes"] = f"follow-up out of {m['after']} (input: what's pressed after it)"
        moves[name] = entry
        added.append(name)
    for item in plan.get("manual", []):
        if item["name"] not in moves:
            moves[item["name"]] = {"input": input_for_name(item["name"]), "cancels": [], "test": f"{item.get('why', 'by hand')}: test by hand"}
            added.append(item["name"])
    return data, added


def dumps(data):
    """the file's own layout: a move per block, a cancel per line (so a git diff shows each change on its own line)"""
    out = ["{", f'  "character": {json.dumps(data.get("character", ""))},']
    extra = [k for k in data if k not in ("character", "moves")]
    for k in extra:
        out.append(f"  {json.dumps(k)}: {json.dumps(data[k], ensure_ascii=False)},")
    out.append('  "moves": {')
    names = list(data["moves"])
    for i, name in enumerate(names):
        m = data["moves"][name]
        out.append(f"    {json.dumps(name)}: {{")
        keys = [k for k in ("input", "test", "notes") if k in m] + [k for k in m if k not in ("input", "test", "notes", "cancels")]
        lines = [f"      {json.dumps(k)}: {json.dumps(m[k], ensure_ascii=False)}" for k in keys]
        cancels = m.get("cancels", [])
        if cancels:
            body = ",\n".join(f"        {json.dumps(c, ensure_ascii=False)}" for c in cancels)
            lines.append(f'      "cancels": [\n{body}\n      ]')
        else:
            lines.append('      "cancels": []')
        out.append(",\n".join(lines))
        out.append("    }" + ("," if i < len(names) - 1 else ""))
    out += ["  }", "}", ""]
    return "\n".join(out)


# --- checks ---

def check(data, known_moves=(), measured=None, expected=()):
    """(errors, notes): errors are things the app can't use; notes are what sticks out (drafts left, moves still to
    test, windows that differ from the latest measurement, moves in `expected` that the file lacks). known_moves:
    every move name the character has (for checking "into"; empty: not checked)."""
    errors, notes = [], []
    moves = data.get("moves", {})
    known = set(known_moves) | set(moves) | set(CLASSES)
    for name, m in moves.items():
        where = f"{name}:"
        if not isinstance(m, dict):
            errors.append(f"{where} should be {{...}}")
            continue
        for k in set(m) - MOVE_KEYS:
            errors.append(f'{where} unknown field "{k}" (fields: {", ".join(sorted(MOVE_KEYS))})')
        if not m.get("input"):
            errors.append(f"{where} no input")
        else:
            try:
                if not eddie_frames(m["input"]):
                    errors.append(f'{where} input "{m["input"]}" presses nothing')
            except ValueError as e:
                errors.append(f"{where} input: {e}")
        cancels = m.get("cancels", [])
        if not isinstance(cancels, list):
            errors.append(f"{where} cancels should be a list [...]")
            continue
        seen = set()
        for c in cancels:
            if not isinstance(c, dict) or "into" not in c:
                errors.append(f'{where} a cancel without "into": {json.dumps(c)}')
                continue
            into = c["into"]
            at = f"{name} xx {into}:"
            if into in seen:
                errors.append(f"{at} listed twice")
            seen.add(into)
            if known_moves and into not in known:
                errors.append(f"{at} {into} isn't one of this character's moves (or a class: {', '.join(CLASSES)})")
            for k in set(c) - CANCEL_KEYS:
                errors.append(f'{at} unknown field "{k}" (use hit, block, whiff, draft, notes)')
            if not any(ctx in c for ctx in CONTEXTS):
                errors.append(f"{at} no hit, block or whiff window")
            for ctx in CONTEXTS:
                if ctx not in c:
                    continue
                w = window(c[ctx])
                if not (w and all(isinstance(x, int) for x in w.values()) and 1 <= w["first"] <= w["last"]):
                    errors.append(f'{at} {ctx} should be {{"first": ..., "last": ...}} frames, 1 <= first <= last: {json.dumps(c[ctx])}')
                    continue
                mw = (((measured or {}).get("moves", {}).get(name) or {}).get(ctx) or {}).get("cancels", {}).get(into)
                if mw and (mw["first"], mw["last"]) != (w["first"], w["last"]) and not c.get("draft"):
                    notes.append(f"{at} {ctx} {w['first']}-{w['last']}, the measurer saw {mw['first']}-{mw['last']}")
        drafts = [c["into"] for c in cancels if isinstance(c, dict) and c.get("draft") and "into" in c]
        if drafts:
            notes.append(f"{where} draft (not tested yet): {', '.join(drafts)}")
        if m.get("test"):
            notes.append(f"{where} to test: {m['test']}")
    missing = [x for x in expected if x not in moves]
    if missing:
        notes.append(f"not in the file yet: {', '.join(missing)}")
    return errors, notes


# --- what the app uses ---

def merge(measured, data):
    """the measured data with each move's cancels replaced by the move file's (the file is the truth where it has the
    move). Moves only in the file get entries with no frame data (links out of them need a dl). Each context entry
    from the file says "hand": true; a draft window says "draft": true."""
    out = json.loads(json.dumps((measured or {}).get("moves", {})))
    for name, m in (data or {}).get("moves", {}).items():
        entry = out.setdefault(name, {})
        if m.get("input"):
            try:
                entry["input_frames"] = eddie_frames(m["input"])
            except ValueError:
                pass
        for ctx in CONTEXTS:
            c = entry.setdefault(ctx, {"valid": False, "note": "no frame data"})
            c["hand"] = True
            c["cancels"] = {x["into"]: dict(window(x[ctx]), **({"draft": True} if x.get("draft") else {}))
                            for x in m.get("cancels", []) if isinstance(x, dict) and window(x.get(ctx))}
    return out
