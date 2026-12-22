#!/usr/bin/env python3
"""Situation Library companion app: a local web app over the mod's library folder (build plan Phase 7).

Run:   python server.py [--library PATH] [--port 8765] [--no-browser]
Then:  http://127.0.0.1:8765  (opens by itself)

The mod and this app never talk to each other: both read and write the library folder
(<Win64>/StriveFrameViewer_library). Edits made here are picked up in game with F9 (scripts, end behaviour) or the next
time the L panel opens (names, decks). Python 3.9+, standard library only. Listens on 127.0.0.1 only.
"""
import argparse
import io
import json
import os
import re
import secrets
import shutil
import sys
import threading
import time
import urllib.parse
import webbrowser
import zipfile
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import movefile  # noqa: E402
from names import Names, expand, is_move  # noqa: E402

if sys.version_info < (3, 9):
    sys.exit(f"The companion app needs Python 3.9 or newer (this is {sys.version.split()[0]}).")

VERSION = "0.1.0"  # keep in step with StriveFrameData/include/version.h

HERE = Path(__file__).resolve().parent
STATIC = HERE / "static"
CONFIG = HERE / "companion_config.json"
# In a release the app sits in Win64 next to the library; in the repo it doesn't, so fall back to the Steam default
NEXT_TO_GAME = HERE.parent / "StriveFrameViewer_library"
STEAM_LIBRARY = Path(r"C:\Program Files (x86)\Steam\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library")

# Same table as the mod (situation.cpp charaName): folder names only, files store the ID
CHARA = ["Sol", "Ky", "May", "Axl", "Chipp", "Potemkin", "Faust", "Millia", "Zato", "Ramlethal",
         "Leo", "Nagoriyuki", "Giovanna", "Anji", "Ino", "Goldlewis", "Jack-O", "Happy Chaos", "Baiken", "Testament",
         "Bridget", "Sin", "Bedman", "Asuka", "Johnny", "Elphelt", "ABA", "Slayer", "Dizzy", "Venom",
         "Unika", "Lucy"]


def rle_frames(rle):
    """situation.json run-length inputs ([frames, numpad, buttons]) -> one (numpad, button bits) per frame"""
    out = []
    for item in rle:
        try:
            n, d, b = int(item[0]), int(item[1]), str(item[2])
        except (TypeError, ValueError, IndexError):
            continue
        bits = int(b, 16) if b.lower().startswith("0x") else sum({"P": 0x10, "K": 0x20, "S": 0x40, "H": 0x80, "D": 0x100}.get(c, 0) for c in b)
        out += [(d, bits)] * n
    return out


# positions for a situation made from scratch stay within this (game units, stage middle 0). The camera's centre stops
# 960 from the middle and it shows 640 either side (action_set.cpp), so the walls are about 1,600,000 out.
STAGE_HALF = 1_550_000


def strip_notes(text):
    """an Eddienput script without its comment lines (the "configs" line and the inputs stay)"""
    lines = text.replace("\r\n", "\n").split("\n")
    return "\n".join(l for l in lines if not l.lstrip().startswith("#"))


def find_variant(data, vid):
    """the recording (situation.json itself) for "", else the variant with that id"""
    if not vid:
        return data
    for v in data.get("variants") or []:
        if v.get("id") == vid:
            return v
    raise ApiError(f"no variant {vid}")


def chara_folder(cid):
    if cid == 34:
        return "Ragna"
    if isinstance(cid, int) and 0 <= cid < len(CHARA):
        return CHARA[cid]
    return f"Chara{cid}"


# drill grading (StriveFrameData/include/grading.h): the app checks and edits conditions; the mod grades
STANCES = ("standing", "crouching", "air")


def validate_success(success, mixup_names):
    """The same checks as grading::parse in the mod, so a bad condition is caught here rather than in game.
    Returns the cleaned list (known keys only, in a fixed order) or raises ApiError."""
    if success is None:
        return None
    if not isinstance(success, list):
        raise ApiError('"success" must be a list of conditions')
    option_names = {n for m in mixup_names or [] for n in m if n}
    names, out = [], []
    for i, c in enumerate(success, 1):
        def bad(what):
            raise ApiError(f"condition {i}: {what}")
        if not isinstance(c, dict):
            bad("must be an object")
        clean = {}
        if c.get("label"):
            clean["label"] = str(c["label"])[:120]
        event = str(c.get("event") or "")
        if not event:
            bad('needs an event (hit, blocked, whiff, ...)')
        clean["event"] = event
        attacker = c.get("attacker") or ""
        if attacker not in ("", "you", "opponent"):
            bad('"attacker" must be you or opponent')
        if attacker:
            clean["attacker"] = attacker
        if c.get("move"):
            clean["move"] = str(c["move"])[:60]
        inputs = c.get("inputs") or []
        if not isinstance(inputs, list) or not all(isinstance(a, str) for a in inputs):
            bad('"inputs" must be a list of move inputs')
        if inputs:
            clean["inputs"] = [a[:40] for a in inputs]
        actions = c.get("actions") or []
        if not isinstance(actions, list) or not all(isinstance(a, str) for a in actions):
            bad('"actions" must be a list of action names')
        if inputs and not actions:
            bad(f"{c.get('move') or ', '.join(inputs)} hasn't been seen in a recording yet, so the game can't recognise it")
        if actions:
            clean["actions"] = actions
        stance = c.get("stance") or ""
        if stance and stance not in STANCES:
            bad('"stance" must be standing, crouching or air')
        if stance:
            clean["stance"] = stance
        if c.get("hit"):
            if not isinstance(c["hit"], int) or c["hit"] < 1:
                bad('"hit" must be a number from 1')
            clean["hit"] = c["hit"]
        if isinstance(c.get("counter"), bool):
            clean["counter"] = c["counter"]
        frm = c.get("from") or "takeover"
        if frm not in ("start", "takeover") and not re.fullmatch(r"mixup:[1-9][0-9]*", frm) and not frm.startswith("option:") and frm not in names:
            bad(f'"from": "{frm}" isn\'t start, takeover, mixup:N, option:NAME or the name of an earlier condition')
        if frm.startswith("option:") and frm[7:] not in option_names:
            bad(f"no mixup option is named {frm[7:]}")
        if frm != "takeover":
            clean["from"] = frm
        w = c.get("within")
        if w is not None:
            if not (isinstance(w, list) and len(w) == 2 and all(isinstance(x, int) and not isinstance(x, bool) for x in w)):
                bad('"within" must be [first, last]')
            if w[0] < 0 or w[1] < w[0]:
                bad('"within" needs 0 <= first <= last')
            clean["within"] = w
        if c.get("not"):
            clean["not"] = True
        when = c.get("when")
        if when is not None:
            if not isinstance(when, dict):
                bad('"when" must be an object')
            if isinstance(when.get("option"), str):
                if when["option"] not in option_names:
                    bad(f"no mixup option is named {when['option']}")
                clean["when"] = {"option": when["option"]}
            else:
                m, o = when.get("mixup", 1), when.get("option")
                if not isinstance(m, int) or not isinstance(o, int) or m < 1 or o < 1:
                    bad('"when" needs {"mixup": N, "option": M} (from 1) or {"option": "name"}')
                clean["when"] = {"mixup": m, "option": o}
        if c.get("name"):
            if clean.get("not"):
                bad("a \"not\" condition can't be named: it has no event to count from")
            clean["name"] = str(c["name"])
            names.append(clean["name"])
        out.append(clean)
    return out


# Schema 4 (17 Dec 2026): neutral situations, P1 / P2 as recorded, one script per character (situation.cpp). Older
# ones are converted by the mod when its library panel opens for their matchup.
SCHEMA = 4
SIDES = ("p1", "p2")
MOVEMENT = ("CmnActFDash", "CmnActBDash", "CmnActJumpPre", "CmnActAirFDash", "CmnActAirBDash", "CmnActBurst", "CmnActRomanCancel")
THEN_VALUES = ["idle", "block", "crouch_block", "dummy"]
MAX_IMPORT = 20 * 1024 * 1024


class ApiError(Exception):
    def __init__(self, message, status=HTTPStatus.BAD_REQUEST):
        super().__init__(message)
        self.status = status


class Library:
    def __init__(self, root: Path):
        self.root = root
        self.lock = threading.Lock()
        self.names = Names(folder_name=chara_folder)

    @property
    def situations(self):
        return self.root / "situations"

    @property
    def decks(self):
        return self.root / "decks"

    def folder(self, rel: str) -> Path:
        """A situation folder from its library-relative path ("Sol/Johnny/<folder>"), refusing anything outside."""
        if not rel or not re.fullmatch(r"[^/\\]+/[^/\\]+/[^/\\]+", rel):
            raise ApiError("bad situation path")
        path = (self.situations / rel).resolve()
        if self.situations.resolve() not in path.parents or not (path / "situation.json").is_file():
            raise ApiError("no such situation", HTTPStatus.NOT_FOUND)
        return path

    def rel(self, folder: Path) -> str:
        return folder.relative_to(self.situations).as_posix()

    # ---- reading ----

    def summary(self, folder: Path):
        rel = self.rel(folder)
        a, b = rel.split("/")[:2]
        item = {"path": rel, "p1": a, "p2": b, "folder": folder.name, "matchup": " vs ".join(sorted((a, b)))}
        try:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        except (OSError, ValueError) as e:
            item.update(name=folder.name, error=f"situation.json unreadable: {e}")
            return item
        start = data.get("start", {})
        item.update(
            name=data.get("name", folder.name), notes=data.get("notes", ""), tags=data.get("tags", []),
            created=data.get("created", ""), schema=data.get("schema"), game_build=data.get("game_build", ""),
            lead_in=start.get("frames_before_tag", 0), length=data.get("length_frames", 0), source=data.get("source", {}),
            takeover=start.get("takeover", True),
            positions={k: ((start.get(k) or {}).get("pos") or [0, 0])[0] for k in SIDES},
            meter={k: (start.get(k) or {}).get("tension", 0) for k in SIDES},
        )
        if data.get("schema") != SCHEMA:
            item["old"] = True
            item["error"] = ("Saved in the old format: open the library in game (L) with this matchup loaded and the mod "
                             "converts it." if data.get("schema") in (2, 3) else f"schema {data.get('schema')} can't be loaded (tag it again)")
            return item
        chars = data.get("characters", {})
        item["chars"] = {k: chars.get(k) for k in SIDES}
        item["p1"], item["p2"] = chara_folder(chars.get("p1")), chara_folder(chars.get("p2"))
        item["matchup"] = " vs ".join(sorted((item["p1"], item["p2"])))
        item["scripts"] = {}
        for k in SIDES:
            sc = (data.get("scripts") or {}).get(k) or {}
            text = ""
            if sc.get("file") and (folder / sc["file"]).is_file():
                text = (folder / sc["file"]).read_text(encoding="utf-8", errors="replace")
            item["scripts"][k] = {"file": sc.get("file", ""), "then": sc.get("then", "idle"),
                                  "mixups": bool(re.search(r"^\s*startmix\b", text, re.M))}
        item["mixups"] = any(v["mixups"] for v in item["scripts"].values())
        item["graded"] = {k: len(((data.get("practise") or {}).get(k) or {}).get("success") or []) for k in SIDES}
        item["variants"] = [{"id": v.get("id", ""), "name": v.get("name", ""),
                             "lead_in": v.get("frames_before_tag", item["lead_in"]), "length": v.get("length_frames", item["length"]),
                             "takeover": v.get("takeover", item["takeover"])}
                            for v in data.get("variants") or [] if v.get("id")]
        return item

    def list(self):
        items = []
        if self.situations.is_dir():
            for you in sorted(self.situations.iterdir()):
                if not you.is_dir():
                    continue
                for opp in sorted(you.iterdir()):
                    if not opp.is_dir():
                        continue
                    for folder in sorted(opp.iterdir(), reverse=True):
                        if (folder / "situation.json").is_file():
                            items.append(self.summary(folder))
        return items

    def detail(self, rel):
        folder = self.folder(rel)
        data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        summary = self.summary(folder)
        if summary.get("old"):
            return {"summary": summary, "json": data, "scripts": {}, "context": [], "actions": {}, "dustloop": {}}
        scripts = {}
        for k in SIDES:
            file = ((data.get("scripts") or {}).get(k) or {}).get("file")
            if file and (folder / file).is_file():
                scripts[k] = (folder / file).read_text(encoding="utf-8", errors="replace")
        self.tidy_variants(folder, data)
        # each variant's scripts, by id
        variant_scripts = {}
        for v in data.get("variants") or []:
            vs = {}
            for k in SIDES:
                file = ((v.get("scripts") or {}).get(k) or {}).get("file")
                if file and re.fullmatch(r"[A-Za-z0-9_.-]+", file) and (folder / file).is_file():
                    vs[k] = (folder / file).read_text(encoding="utf-8", errors="replace")
            variant_scripts[v.get("id", "")] = vs
        context = self.context_states(folder)
        # moves seen for each character in the recording, in notation
        chars = data.get("characters", {})
        seen = {k: set() for k in SIDES}
        for row in context:
            for k in SIDES:
                seen[k].add(row[k])
        self.learn_names()
        actions = {k: self.names.table(chars.get(k), [a for a in seen[k] if is_move(a) or a in MOVEMENT]) for k in SIDES}
        moves = {k: self.move_list(chars.get(k), seen[k]) for k in SIDES}
        # the side to show grading for first: the character you practised as most recently (the mod's settings.json)
        practise_default = "p1"
        try:
            recent = json.loads((self.root / "settings.json").read_text(encoding="utf-8")).get("practise_as") or []
        except (OSError, ValueError):
            recent = []
        for cid in recent:
            hits = [k for k in SIDES if chars.get(k) == cid]
            if hits:
                practise_default = hits[0]
                break
        return {"summary": summary, "json": data, "scripts": scripts, "context": context,
                "practise_default": practise_default, "actions": actions, "moves": moves,
                "movedata": {k: self.movedata(chars.get(k)) for k in SIDES},
                "variant_scripts": variant_scripts, "dustloop": {k: self.names.moves(chars.get(k)) for k in SIDES}}

    def move_list(self, chara, seen=()):
        """every move the character has, for the condition editor: movement, then Dustloop's moves (normals, specials,
        supers, ...), each with its label and the action names it is ("actions" empty: no recording has shown which
        action it is yet, so it can't be graded)"""
        out = []
        for inp in ("Dash", "Backdash", "Jump", "Airdash", "Air backdash", "Burst", "RC"):
            out.append({"input": inp, "label": inp, "type": "movement", "actions": self.names.actions_for(chara, inp, seen)})
        for m in self.names.moves(chara):
            for inp in expand(m["input"]):
                out.append({"input": inp, "label": self.names.describe(chara, inp), "type": m["type"] or "other",
                            "actions": self.names.actions_for(chara, inp, seen)})
        return out

    def movedata(self, chara):
        """a character's moves for the combo console and the timeline: frame data from the measurer (moveprobe.h; the
        checked copy shipped with the app, else the latest measurement in the library), with the cancels from the
        character's move file (data/moves, tested by hand: movefile.py) where it has the move. None if neither."""
        name = chara_folder(chara)
        measured, checked = None, False
        for path, ok in ((HERE / "data" / "movedata" / f"{name}.json", True), (self.root / "movedata" / f"{name}.json", False)):
            try:
                measured, checked = json.loads(path.read_text(encoding="utf-8")), ok
                break
            except (OSError, ValueError):
                continue
        hand, error = None, ""
        try:
            hand = movefile.load(movefile.path_for(name))
        except movefile.MoveFileError as e:
            error = str(e)
        if measured is None and hand is None:
            return {"moves": {}, "checked": False, "move_file": False, "move_file_error": error} if error else None
        return {"checked": checked, "moves": movefile.merge(measured, hand), "move_file": hand is not None,
                "move_file_error": error}

    def learn_names(self):
        """name the actions no table knows from every recording in the library (names.learn), once per change"""
        files = sorted(self.situations.glob("*/*/*/situation.json")) if self.situations.is_dir() else []
        stamp = tuple((str(f), f.stat().st_mtime) for f in files)
        md_files = [HERE / "data" / "movedata", self.root / "movedata"]
        stamp = stamp + tuple((str(p), p.stat().st_mtime) for d in md_files if d.is_dir() for p in sorted(d.glob("*.json")))
        if getattr(self, "_learned_stamp", None) == stamp:
            return
        self._learned_stamp = stamp
        recordings = {}
        for f in files:
            try:
                data = json.loads(f.read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if data.get("schema") != SCHEMA or not isinstance(data.get("as_recorded"), dict):
                continue
            states = self.context_states(f.parent)
            for k in SIDES:
                chara = (data.get("characters") or {}).get(k)
                frames = rle_frames(data["as_recorded"].get(k) or [])
                if not frames or not states:
                    continue
                recordings.setdefault(chara, []).append(
                    [(states[i][k],) + frames[min(i, len(frames) - 1)] for i in range(len(states))])
        for chara, recs in recordings.items():
            self.names.learn(chara, recs)
        # measured moves (moveprobe.h) say exactly which action each input is
        for cid in list(range(len(CHARA))) + [34]:
            md = self.movedata(cid)
            if not md:
                continue
            table = self.names.learned.setdefault(cid, {})
            for inp, m in md["moves"].items():
                for ctx in ("whiff", "hit", "block"):
                    action = (m.get(ctx) or {}).get("action")
                    if action and self.names.lookup(cid, action)[1] in (None, "learned"):
                        table[action] = inp
                        break

    @staticmethod
    def context_states(folder: Path):
        """context.csv: each character's recorded action per frame from the start frame (offset 0): [{p1, p2}]"""
        out = []
        ctx = folder / "context.csv"
        if not ctx.is_file():
            return out
        lines = ctx.read_text(encoding="utf-8", errors="replace").splitlines()
        if not lines:
            return out
        head = lines[0].split(",")
        col = {name: i for i, name in enumerate(head)}
        for line in lines[1:]:
            v = line.split(",")
            if len(v) < len(head):
                continue
            try:
                if int(v[col["offset"]]) < 0:
                    continue
            except (KeyError, ValueError):
                continue
            out.append({k: v[col[f"{k}_state"]] if f"{k}_state" in col else "" for k in SIDES})
        return out

    # ---- writing ----

    @staticmethod
    def write_json(path: Path, data):
        """Top-level keys one per line, values compact, like the mod writes them; written via a temp file."""
        lines = ["{"]
        keys = list(data.keys())
        for i, k in enumerate(keys):
            v = data[k]
            if isinstance(v, dict) and k in ("start",):
                inner = ",\n".join(f"    {json.dumps(kk)}: {json.dumps(vv, separators=(', ', ': '))}" for kk, vv in v.items())
                text = "{\n" + inner + "\n  }"
            else:
                text = json.dumps(v, separators=(", ", ": "), ensure_ascii=False)
            lines.append(f"  {json.dumps(k)}: {text}" + ("," if i + 1 < len(keys) else ""))
        lines.append("}")
        tmp = path.with_suffix(".tmp")
        tmp.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        os.replace(tmp, path)

    def update_meta(self, rel, body):
        folder = self.folder(rel)
        with self.lock:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
            if "name" in body:
                name = str(body["name"]).strip()
                if not name:
                    raise ApiError("the name can't be empty")
                data["name"] = name[:120]
            if "notes" in body:
                data["notes"] = str(body["notes"])[:4000]
            if "tags" in body:
                tags = body["tags"] if isinstance(body["tags"], list) else []
                data["tags"] = sorted({str(t).strip().lower()[:40] for t in tags if str(t).strip()})
            if data.get("schema") != SCHEMA and ("cpu" in body or "practise" in body or "timing" in body):
                raise ApiError("convert it first: open the library in game (L) with this matchup loaded")
            # the recording or one of its variants: CPU settings, conditions and timing go there
            tgt = find_variant(data, body.get("variant") or "")
            # the original's timing, start positions and meter can be edited: as recorded, they're kept once in
            # as_recorded.tagged, so "Reset to original" can always put them back
            rec = data.get("as_recorded") if isinstance(data.get("as_recorded"), dict) else None
            st = data.get("start", {})
            if rec is not None and "tagged" not in rec and (("timing" in body and tgt is data) or "positions" in body or "meter" in body):
                rec["tagged"] = {"lead_in": st.get("frames_before_tag", 0), "length": data.get("length_frames", 0),
                                 "takeover": st.get("takeover", True),
                                 "positions": {k: ((st.get(k) or {}).get("pos") or [0, 0])[0] for k in SIDES}}
            if rec is not None and "meter" in body and "meter" not in rec["tagged"]:  # tagged before meter could be edited
                rec["tagged"]["meter"] = {k: (st.get(k) or {}).get("tension", 0) for k in SIDES}
            if "positions" in body:  # the characters' start positions (stage-relative x), for every variant
                ps = body["positions"] or {}
                for k, x in ps.items():
                    if k not in SIDES or not isinstance(x, int) or isinstance(x, bool) or abs(x) > STAGE_HALF:
                        raise ApiError(f"positions are p1 / p2 x, from -{STAGE_HALF} to {STAGE_HALF}")
                xs = lambda: [((data.get("start", {}).get(k) or {}).get("pos") or [0, 0])[0] for k in SIDES]
                before = xs()
                for k, x in ps.items():
                    side = data.setdefault("start", {}).setdefault(k, {})
                    pos = side.get("pos") or [0, 0]
                    side["pos"] = [x, pos[1] if len(pos) > 1 else 0]
                after = xs()
                if after[0] == after[1]:
                    raise ApiError("the characters can't stand on the same spot")
                # moved past each other: both turn round, so whoever faced the other still does
                if (before[0] < before[1]) != (after[0] < after[1]):
                    for k in SIDES:
                        side = data["start"][k]
                        if side.get("facing") in ("left", "right"):
                            side["facing"] = "left" if side["facing"] == "right" else "right"
            if "meter" in body:  # the characters' starting tension (0 to 10000, 100.00%), for every variant
                ms = body["meter"] or {}
                for k, t in ms.items():
                    if k not in SIDES or not isinstance(t, int) or isinstance(t, bool) or not 0 <= t <= 10000:
                        raise ApiError("meter is p1 / p2 tension, from 0 to 10000")
                    data.setdefault("start", {}).setdefault(k, {})["tension"] = t
            if "timing" in body:
                t = body["timing"] or {}
                lead, length = t.get("lead_in"), t.get("length")
                if not all(isinstance(x, int) and not isinstance(x, bool) for x in (lead, length)) or lead < 0 or length < 1:
                    raise ApiError("timing needs a takeover frame (0 or more) and a length (1 or more)")
                if lead + length > 60 * 60:
                    raise ApiError("a situation can't be longer than a minute")
                takeover = t.get("takeover", True)
                if not isinstance(takeover, bool):
                    raise ApiError("takeover is true or false")
                holder = data.setdefault("start", {}) if tgt is data else tgt
                if tgt is data:
                    data["start"]["frames_before_tag"], data["length_frames"] = lead, length
                else:
                    tgt["frames_before_tag"], tgt["length_frames"] = lead, length
                # no takeover: both characters play their scripts (nobody takes control). A variant says it either
                # way (else it follows the original's)
                if tgt is not data:
                    holder["takeover"] = takeover
                elif takeover:
                    holder.pop("takeover", None)
                else:
                    holder["takeover"] = False
            # per character as the CPU: what follows its script, and names for its mixup options
            for k, cpu in (body.get("cpu") or {}).items():
                if k not in SIDES or not isinstance(cpu, dict):
                    raise ApiError("cpu settings are per side: p1 or p2")
                sc = tgt.setdefault("scripts", {}).setdefault(k, {})
                if "then" in cpu:
                    if cpu["then"] not in THEN_VALUES:
                        raise ApiError(f"then must be one of {', '.join(THEN_VALUES)}")
                    sc["then"] = cpu["then"]
                if "mixup_names" in cpu:
                    mn = cpu["mixup_names"]
                    if not isinstance(mn, list) or not all(isinstance(m, list) for m in mn):
                        raise ApiError("mixup_names must be a list of lists of names")
                    mn = [[str(n).strip()[:40] for n in m] for m in mn]
                    for m in mn:
                        named = [n for n in m if n]
                        if len(named) != len(set(named)):
                            raise ApiError("two options of one mixup have the same name")
                    if any(any(m) for m in mn):
                        sc["mixup_names"] = mn
                    else:
                        sc.pop("mixup_names", None)
            # per character you practise as: the grading conditions (checked against the other script's mixup names)
            for k, pr in (body.get("practise") or {}).items():
                if k not in SIDES or not isinstance(pr, dict):
                    raise ApiError("practise settings are per side: p1 or p2")
                other = "p2" if k == "p1" else "p1"
                names = ((tgt.get("scripts") or {}).get(other) or {}).get("mixup_names")
                try:
                    success = validate_success(pr.get("success"), names)
                except ApiError as e:
                    raise ApiError(f"practising as {chara_folder(data['characters'][k])}: {e}")
                mine = tgt.setdefault("practise", {}).setdefault(k, {})
                if success:
                    mine["success"] = success
                else:
                    mine.pop("success", None)
                    if not mine:
                        tgt["practise"].pop(k)
                if not tgt["practise"]:
                    tgt.pop("practise")
            self.write_json(folder / "situation.json", data)
        return self.summary(folder)

    def write_script(self, rel, key, text, variant=""):
        folder = self.folder(rel)
        data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        tgt = find_variant(data, variant)
        file = ((tgt.get("scripts") or {}).get(key) or {}).get("file") if key in SIDES else None
        if data.get("schema") != SCHEMA or not file:
            raise ApiError("unknown script (old-format situations are converted when the library opens in game)")
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", file) or not (folder / file).is_file():
            raise ApiError("the script file is missing")
        if len(text) > 1_000_000:
            raise ApiError("script too long")
        with self.lock:
            tmp = folder / (file + ".tmp")
            tmp.write_text(text.replace("\r\n", "\n"), encoding="utf-8", newline="\n")
            os.replace(tmp, folder / file)
        return {"ok": True}

    def variant(self, rel, body):
        """make, rename or delete a variant. new: a copy of the recording or of another variant ("from"), with its own
        script files (v<n>_p1_<Character>.txt); returns the summary plus the variant's id"""
        folder = self.folder(rel)
        with self.lock:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
            if data.get("schema") != SCHEMA:
                raise ApiError("convert it first: open the library in game (L) with this matchup loaded")
            variants = data.setdefault("variants", [])
            action = body.get("action")
            if action == "new":
                src = find_variant(data, body.get("from") or "")
                used = {v.get("id") for v in variants}
                n = 1
                while f"v{n}" in used:
                    n += 1
                vid = f"v{n}"
                name = str(body.get("name") or "").strip()[:60] or f"Edit {n}"
                v = {"id": vid, "name": name,
                     "frames_before_tag": src.get("frames_before_tag", data.get("start", {}).get("frames_before_tag", 0)),
                     "length_frames": src.get("length_frames", data.get("length_frames", 0)),
                     "scripts": {}, "practise": json.loads(json.dumps(src.get("practise") or {}))}
                for k in SIDES:
                    sc = json.loads(json.dumps((src.get("scripts") or {}).get(k) or {}))
                    old = sc.get("file", "")
                    new = f"{vid}_{k}_{chara_folder((data.get('characters') or {}).get(k))}.txt"
                    if old and (folder / old).is_file():
                        # the copy drops the recording's notes about what was played (they don't hold for an edit)
                        text = (folder / old).read_text(encoding="utf-8", errors="replace")
                        (folder / new).write_text(strip_notes(text), encoding="utf-8", newline="\n")
                    sc["file"] = new
                    v["scripts"][k] = sc
                if not v["practise"]:
                    v.pop("practise")
                variants.append(v)
            elif action == "rename":
                v = find_variant(data, body.get("id") or "")
                if v is data:
                    raise ApiError("the original can't be renamed: rename the situation instead")
                name = str(body.get("name") or "").strip()[:60]
                if not name:
                    raise ApiError("the name can't be empty")
                v["name"] = name
                vid = v["id"]
            elif action == "delete":
                v = find_variant(data, body.get("id") or "")
                if v is data:
                    raise ApiError("the original can't be deleted")
                for sc in (v.get("scripts") or {}).values():
                    f = sc.get("file", "")
                    if re.fullmatch(r"v[0-9]+_[A-Za-z0-9_.-]+", f) and (folder / f).is_file():
                        (folder / f).unlink()
                variants.remove(v)
                vid = ""
            else:
                raise ApiError("unknown variant action")
            if not variants:
                data.pop("variants")
            self.write_json(folder / "situation.json", data)
        out = self.summary(folder)
        out["variant"] = vid
        return out

    def tidy_variants(self, folder, data):
        """variants made on 18 Dec 2026: drop the copied notes about the recording from their scripts, and call the
        variant made from earlier edits "Edit" (was "Edited")"""
        changed = False
        for v in data.get("variants") or []:
            if v.get("name") == "Edited":
                v["name"] = "Edit"
                changed = True
            for sc in (v.get("scripts") or {}).values():
                f = sc.get("file", "")
                if not re.fullmatch(r"v[0-9]+_[A-Za-z0-9_.-]+", f) or not (folder / f).is_file():
                    continue
                text = (folder / f).read_text(encoding="utf-8", errors="replace")
                clean = strip_notes(text)
                if clean != text:
                    with self.lock:
                        (folder / f).write_text(clean, encoding="utf-8", newline="\n")
        if changed:
            with self.lock:
                self.write_json(folder / "situation.json", data)

    def game_status(self):
        """the mod's heartbeat (written every 2 s in training mode): how many seconds ago, or None"""
        try:
            r = json.loads((self.root / "game_status.json").read_text(encoding="utf-8"))
            return {"age": int(time.time()) - int(r.get("time", 0)), "mod_version": r.get("mod_version", ""),
                    "loaded": r.get("loaded")}
        except (OSError, ValueError):
            return {"age": None}

    def play(self, rel, variant):
        """ask the running game to load a situation (the mod checks play.json twice a second in training mode)"""
        folder = self.folder(rel)
        if variant:
            find_variant(json.loads((folder / "situation.json").read_text(encoding="utf-8")), variant)
        sent = int(time.time())
        with self.lock:
            tmp = self.root / "play.json.tmp"
            tmp.write_text(json.dumps({"path": rel, "variant": variant, "time": sent}) + "\n", encoding="utf-8")
            os.replace(tmp, self.root / "play.json")
        return {"time": sent}

    def play_result(self, sent):
        """the game's answer to a Play request, once it has one"""
        try:
            r = json.loads((self.root / "play_result.json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {"done": False}
        return {"done": r.get("time") == sent, "message": r.get("message", "")}

    def delete(self, rel):
        """a situation gone for good (the app asks first): situations are quick to make again from their replay"""
        folder = self.folder(rel)
        with self.lock:
            shutil.rmtree(folder)
        return {"ok": True}

    # ---- decks ----

    def list_decks(self):
        out = []
        if self.decks.is_dir():
            for p in sorted(self.decks.glob("*.json")):
                try:
                    d = json.loads(p.read_text(encoding="utf-8"))
                except (OSError, ValueError):
                    continue
                out.append({"file": p.name, "name": d.get("name", p.stem), "situations": [str(s) for s in d.get("situations", [])]})
        return out

    def save_deck(self, body):
        name = str(body.get("name", "")).strip()
        if not name:
            raise ApiError("a deck needs a name")
        items = [str(s) for s in body.get("situations", []) if isinstance(s, str)]
        file = body.get("file") or (re.sub(r"[^A-Za-z0-9_-]+", "_", name).strip("_").lower() or "deck") + ".json"
        if not re.fullmatch(r"[A-Za-z0-9_-]+\.json", file):
            raise ApiError("bad deck file name")
        self.decks.mkdir(parents=True, exist_ok=True)
        if not body.get("file"):
            base, n = file[:-5], 2
            while (self.decks / file).exists():
                file = f"{base}_{n}.json"
                n += 1
        with self.lock:
            tmp = self.decks / (file + ".tmp")
            tmp.write_text(json.dumps({"name": name[:80], "situations": items}, indent=2) + "\n", encoding="utf-8")
            os.replace(tmp, self.decks / file)
        return {"file": file, "name": name, "situations": items}

    def delete_deck(self, file):
        if not re.fullmatch(r"[A-Za-z0-9_-]+\.json", file or ""):
            raise ApiError("bad deck file name")
        p = self.decks / file
        if p.is_file():
            p.unlink()
        return {"ok": True}

    # ---- sharing ----

    def export_zip(self, rel):
        folder = self.folder(rel)
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            for p in sorted(folder.iterdir()):
                if p.is_file() and not p.name.endswith(".tmp"):
                    z.write(p, f"{folder.name}/{p.name}")
        return buf.getvalue(), folder.name + ".zip"

    def new_situation(self, body):
        """A situation made from scratch: both characters standing at the chosen positions, facing each other, with
        empty scripts to fill in. No recording (nothing to reset to, no drift check)."""
        ids = {c: i for i, c in enumerate(CHARA)}
        ids["Ragna"] = 34
        p1, p2 = ids.get(body.get("p1")), ids.get(body.get("p2"))
        if p1 is None or p2 is None:
            raise ApiError("pick both characters")
        x1, x2 = body.get("x1"), body.get("x2")
        if not all(isinstance(x, int) and not isinstance(x, bool) for x in (x1, x2)):
            raise ApiError("positions must be whole numbers")
        x1, x2 = (max(-STAGE_HALF, min(STAGE_HALF, x)) for x in (x1, x2))
        if x1 == x2:
            raise ApiError("the characters can't stand on the same spot")
        length = body.get("length", 180)
        if not isinstance(length, int) or not 1 <= length <= 3600:
            raise ApiError("length must be 1 to 3600 frames")
        tension = body.get("tension", 0)
        if not isinstance(tension, int) or not 0 <= tension <= 10000:
            raise ApiError("tension must be 0 to 10000")
        # the most recent game version a situation was saved on (the mod warns when it differs from the running one)
        build = ""
        for item in sorted(self.list(), key=lambda x: x.get("folder", ""), reverse=True):
            if item.get("game_build"):
                build = item["game_build"]
                break

        def side(x, other):
            # neutral standing, as a recorded idle stand looks (enable_flag: everything allowed)
            return {"state": "CmnActStand", "action_time": 1, "pos": [x, 0], "vel": [0, 0], "pushback": 0,
                    "facing": "right" if other > x else "left", "hp": 420, "tension": tension, "burst": 15000, "risc": 0,
                    "can_act": True, "in_hitstun": False, "hitstun": 0, "in_blockstun": False, "blockstun": 0,
                    "enable_flag": "0xB001716E", "attack_flag": "0x00000000"}

        now = time.localtime()
        sid = secrets.token_hex(3)
        n1, n2 = chara_folder(p1), chara_folder(p2)
        folder = self.situations / n1 / n2 / f"{time.strftime('%Y%m%d_%H%M%S', now)}_{sid}"
        folder.mkdir(parents=True, exist_ok=False)
        data = {
            "schema": SCHEMA, "id": sid, "name": f"{n1} vs {n2} - new {time.strftime('%H:%M', now)}", "notes": "", "tags": [],
            "created": time.strftime("%Y-%m-%dT%H:%M:%S", now), "game_build": build, "mod_version": VERSION,
            "characters": {"p1": p1, "p2": p2}, "length_frames": length,
            # no camera: the mod centres it on the characters, clamped at the walls
            "start": {"method": "semantic", "frames_before_tag": 0, "stage_relative": True,
                      "p1": side(x1, x2), "p2": side(x2, x1)},
            "source": {"kind": "scratch"}, "reset": {"mode": "auto", "after_frames": length},
            "scripts": {"p1": {"file": f"p1_{n1}.txt", "then": "idle"}, "p2": {"file": f"p2_{n2}.txt", "then": "idle"}},
        }
        for k, n in (("p1", n1), ("p2", n2)):
            text = (f"configs\\ggst.json\n# {n} ({k.upper()}), made from scratch in the companion app.\n"
                    "# Practising as this character, you take over at the takeover frame; as the CPU, all of it plays,\n"
                    "# then \"then\" (situation.json, scripts) decides what follows.\n"
                    "# Directions are relative to this character's facing (6 = forward).\nW1\n")
            (folder / f"{k}_{n}.txt").write_text(text, encoding="utf-8", newline="\n")
        self.write_json(folder / "situation.json", data)
        return self.summary(folder)

    def import_zip(self, raw: bytes):
        if len(raw) > MAX_IMPORT:
            raise ApiError("zip too large")
        try:
            z = zipfile.ZipFile(io.BytesIO(raw))
        except zipfile.BadZipFile:
            raise ApiError("not a zip file")
        names = [n for n in z.namelist() if not n.endswith("/")]
        json_names = [n for n in names if n.rsplit("/", 1)[-1] == "situation.json"]
        if len(json_names) != 1:
            raise ApiError("the zip must hold exactly one situation.json")
        prefix = json_names[0][: -len("situation.json")]
        try:
            data = json.loads(z.read(json_names[0]).decode("utf-8"))
            chars = data["characters"]
            # schema 4: situations/<P1>/<P2>/; older: situations/<you>/<opponent>/ (the mod converts it later)
            you, opp = (chara_folder(chars["p1"]), chara_folder(chars["p2"])) if "p1" in chars else \
                (chara_folder(chars["you"]), chara_folder(chars["opponent"]))
        except (ValueError, KeyError, TypeError):
            raise ApiError("situation.json in the zip is unreadable")
        base = re.sub(r"[^A-Za-z0-9_-]+", "_", prefix.strip("/").rsplit("/", 1)[-1] or f"imported_{data.get('id', 'x')}")
        dest = self.situations / you / opp / base
        n = 2
        while dest.exists():
            dest = self.situations / you / opp / f"{base}_{n}"
            n += 1
        with self.lock:
            dest.mkdir(parents=True)
            for name in names:
                if not name.startswith(prefix):
                    continue
                leaf = name[len(prefix):]
                if "/" in leaf or "\\" in leaf or leaf in ("", ".", "..") or not re.fullmatch(r"[A-Za-z0-9_.-]+", leaf):
                    continue  # only the situation's own flat files
                (dest / leaf).write_bytes(z.read(name))
        return {"path": self.rel(dest)}


def make_handler(lib: Library):
    class Handler(BaseHTTPRequestHandler):
        server_version = "SituationLibrary/1"

        def log_message(self, fmt, *args):  # quiet
            pass

        def send_json(self, obj, status=HTTPStatus.OK):
            body = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def body(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n > MAX_IMPORT:
                raise ApiError("request too large")
            return self.rfile.read(n)

        def json_body(self):
            try:
                return json.loads(self.body().decode("utf-8") or "{}")
            except ValueError:
                raise ApiError("bad JSON")

        def handle_api(self, method):
            url = urllib.parse.urlparse(self.path)
            q = dict(urllib.parse.parse_qsl(url.query))
            route = (method, url.path)
            if route == ("GET", "/api/library"):
                return self.send_json({"version": VERSION, "library": str(lib.root), "exists": lib.root.is_dir(),
                                       "situations": lib.list(), "decks": lib.list_decks(),
                                       "characters": [{"id": i, "name": chara_folder(i)} for i in list(range(len(CHARA))) + [34]]})
            if route == ("GET", "/api/situation"):
                return self.send_json(lib.detail(q.get("path", "")))
            if route == ("GET", "/api/game"):
                return self.send_json(lib.game_status())
            if route == ("GET", "/api/play_result"):
                return self.send_json(lib.play_result(int(q.get("time", "0") or 0)))
            if route == ("GET", "/api/export"):
                data, name = lib.export_zip(q.get("path", ""))
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "application/zip")
                self.send_header("Content-Disposition", f'attachment; filename="{name}"')
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                return self.wfile.write(data)
            if method == "POST":
                # a page on another site can't post here: require our own header (sent by app.js)
                if self.headers.get("X-Situation-Library") != "1":
                    raise ApiError("missing app header", HTTPStatus.FORBIDDEN)
                if url.path == "/api/import":
                    return self.send_json(lib.import_zip(self.body()))
                b = self.json_body()
                if url.path == "/api/situation/meta":
                    return self.send_json(lib.update_meta(b.get("path", ""), b))
                if url.path == "/api/situation/script":
                    return self.send_json(lib.write_script(b.get("path", ""), b.get("key", ""), str(b.get("text", "")), str(b.get("variant") or "")))
                if url.path == "/api/situation/variant":
                    return self.send_json(lib.variant(b.get("path", ""), b))
                if url.path == "/api/situation/new":
                    return self.send_json(lib.new_situation(b))
                if url.path == "/api/play":
                    return self.send_json(lib.play(b.get("path", ""), str(b.get("variant") or "")))
                if url.path == "/api/situation/delete":
                    return self.send_json(lib.delete(b.get("path", "")))
                if url.path == "/api/deck":
                    return self.send_json(lib.save_deck(b))
                if url.path == "/api/deck/delete":
                    return self.send_json(lib.delete_deck(b.get("file", "")))
            raise ApiError("not found", HTTPStatus.NOT_FOUND)

        def serve_static(self):
            path = urllib.parse.urlparse(self.path).path
            name = "index.html" if path in ("/", "") else path.lstrip("/")
            target = (STATIC / name).resolve()
            if STATIC.resolve() not in target.parents or not target.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            types = {".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml"}
            data = target.read_bytes()
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", types.get(target.suffix, "application/octet-stream") + "; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def dispatch(self, method):
            try:
                if self.path.startswith("/api/"):
                    self.handle_api(method)
                elif method == "GET":
                    self.serve_static()
                else:
                    self.send_error(HTTPStatus.NOT_FOUND)
            except ApiError as e:
                self.send_json({"error": str(e)}, e.status)
            except Exception as e:  # keep the server up; show the problem in the page
                self.send_json({"error": f"{type(e).__name__}: {e}"}, HTTPStatus.INTERNAL_SERVER_ERROR)

        def do_GET(self):
            self.dispatch("GET")

        def do_POST(self):
            self.dispatch("POST")

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--library", help="the StriveFrameViewer_library folder (remembered in companion_config.json)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()

    config = {}
    if CONFIG.is_file():
        try:
            config = json.loads(CONFIG.read_text(encoding="utf-8"))
        except ValueError:
            pass
    if args.library or config.get("library"):
        library = Path(args.library or config["library"])
    elif (HERE.parent / "GGST-Win64-Shipping.exe").is_file():
        library = NEXT_TO_GAME
    else:
        library = STEAM_LIBRARY
    if args.library:
        CONFIG.write_text(json.dumps({"library": str(library)}, indent=2) + "\n", encoding="utf-8")
    if not library.is_dir():
        print(f"Library folder not found: {library}\nStart the game with the mod once, or pass --library <path>.", file=sys.stderr)

    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(Library(library)))
    url = f"http://127.0.0.1:{args.port}/"
    print(f"Situation Library {VERSION}: {url}  (library: {library})  Ctrl+C to stop")
    if not args.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
