"""Name table: the game's internal action names -> the move's input and name, the way players know them.

The mod's events and grading use the game's action names (NmlAtk5CFar, CmnActFDash, ELP_Special4, ...). People read and
pick moves as an input and, for specials and supers, Dustloop's name: f.S, Dash, "Bomb-Bomb Chocolat (214H)". Nobody
using the app should have to fix a name, so the table is ours. Sources, in order:

  1. shipped table   data/names/<Character>.json, {"<action>": "<input>"}: checked by hand against recordings, for
                     characters whose internal names say nothing (Elphelt's ELP_Special4 is 214H). Part of the repo.
  2. normals by rule NmlAtk[Air]<digit><A-E>[Near|Far]: A = P, B = K, C = S, D = H, E = D. NmlAtk5CNear -> c.S,
                     NmlAtk5CFar -> f.S, NmlAtkAir5D -> j.H, NmlAtkAir2D -> j.2H
  3. common actions  a fixed table of CmnAct names (dash, jump, burst, RC, ...)
  4. Dustloop names  a special's internal name compared word by word with Dustloop's move names, ignoring case,
                     spaces and punctuation, with Air = Aerial: GunFlame = Gun Flame, AirBanditBringer = Aerial Bandit
                     Bringer, VolcanicViperH = H Volcanic Viper. Only a unique match counts.
  5. learned         from the recordings in the library: when a move starts, the inputs just before it (motion and
                     button) are matched with the character's Dustloop inputs (learn()). An action is named once the
                     recordings agree on it.

The input is the concrete one used (236S, not Dustloop's "236S/H"); describe() adds Dustloop's name for specials and
supers.
"""
import json
import re
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
DUSTLOOP_FILE = HERE / "data" / "dustloop" / "MoveData_GGST.json"
TABLE_DIR = HERE / "data" / "names"

# mod character ID -> Dustloop's character name (IDs as in situation.cpp charaName; 32-33 not known yet)
DUSTLOOP_NAME = {
    0: "Sol Badguy", 1: "Ky Kiske", 2: "May", 3: "Axl Low", 4: "Chipp Zanuff", 5: "Potemkin", 6: "Faust",
    7: "Millia Rage", 8: "Zato-1", 9: "Ramlethal Valentine", 10: "Leo Whitefang", 11: "Nagoriyuki", 12: "Giovanna",
    13: "Anji Mito", 14: "I-No", 15: "Goldlewis Dickinson", 16: "Jack-O", 17: "Happy Chaos", 18: "Baiken",
    19: "Testament", 20: "Bridget", 21: "Sin Kiske", 22: "Bedman", 23: "Asuka R", 24: "Johnny",
    25: "Elphelt Valentine", 26: "A.B.A", 27: "Slayer", 28: "Queen Dizzy", 29: "Venom", 30: "Unika", 31: "Lucy",
    34: "Ragna the Bloodedge",
}

BUTTON = {"A": "P", "B": "K", "C": "S", "D": "H", "E": "D"}
LETTER = {v: k for k, v in BUTTON.items()}
NORMAL_RE = re.compile(r"^NmlAtk(Air)?([1-9])([A-E])(Near|Far)?$")
BUTTON_BITS = {"P": 0x10, "K": 0x20, "S": 0x40, "H": 0x80, "D": 0x100}

COMMON = {
    "CmnActFDash": "Dash", "CmnActBDash": "Backdash", "CmnActJumpPre": "Jump", "CmnActJump": "Jump",
    "CmnActAirFDash": "Airdash", "CmnActAirBDash": "Air backdash", "CmnActBurst": "Burst",
    "CmnActRomanCancel": "RC", "CmnActFWalk": "Walk forward", "CmnActBWalk": "Walk back",
    "CmnActCrouch2Stand": "Stand up", "CmnActStand2Crouch": "Crouch", "CmnActJumpLanding": "Landing",
    "CmnActLandingStiff": "Landing recovery",
    # throws: the throw's own action (NmlAtkThrow, checked against a recording), then ThrowExe once it connects
    "NmlAtkThrow": "6D or 4D", "NmlAtkAirThrow": "j.6D or j.4D", "ThrowExe": "Throw connected",
}

SPECIAL_TYPES = ("special", "super", "spell")


def _words(text):
    """lower-case words: split camel case and digits, drop punctuation, Aerial -> air"""
    text = re.sub(r"([a-z])([A-Z])", r"\1 \2", text)
    text = re.sub(r"([A-Za-z])([0-9])", r"\1 \2", text)
    text = re.sub(r"([0-9])([A-Za-z])", r"\1 \2", text)
    words = [w.lower() for w in re.split(r"[^A-Za-z0-9]+", text) if w]
    return sorted("air" if w == "aerial" else w for w in words)


def expand(inp):
    """Dustloop's input with alternatives -> the concrete inputs: "236S/H" -> 236S, 236H; "214[P/K/S]" -> 214[P],
    214[K], 214[S]; "214S~P/K~K" -> 214S~P~K, 214S~K~K. Anything with spaces ("6D or 4D") stays as it is."""
    if " " in inp or "/" not in inp:
        return [inp]
    m = re.search(r"([A-Z\]\[]?)((?:[PKSHD]/)+[PKSHD])([\]\[]?)", inp)
    if not m:
        return [inp]
    out = []
    for b in m.group(2).split("/"):
        out += expand(inp[:m.start(2)] + b + inp[m.end(2):])
    return out


def parse_input(inp):
    """a concrete special input -> (air, motion digits, button, follow-ups) or None: "j.236S" -> (True, "236", "S", []),
    "214S~K" -> (False, "214", "S", ["K"]), "214]K[" -> (False, "214", "K", [])"""
    m = re.fullmatch(r"(j\.)?([1-9]{2,})[\[\]]?([PKSHD])[\[\]]?((?:~[PKSHD])*)", inp)
    if not m:
        return None
    return bool(m.group(1)), m.group(2), m.group(3), [x for x in m.group(4).split("~") if x]


class Names:
    def __init__(self, dustloop_file=DUSTLOOP_FILE, table_dir=TABLE_DIR, folder_name=None):
        self.table_dir = Path(table_dir)
        self.folder_name = folder_name or (lambda cid: f"Chara{cid}")
        self.learned = {}  # chara -> {action: input}
        try:
            data = json.loads(Path(dustloop_file).read_text(encoding="utf-8"))
            self.dustloop = data.get("characters", {})
        except (OSError, ValueError):
            self.dustloop = {}

    # ---- Dustloop

    def moves(self, chara):
        """the character's Dustloop moves: [{"input", "name", "type"}], sorted by input"""
        rows = self.dustloop.get(DUSTLOOP_NAME.get(chara, ""), [])
        out = [{"input": r.get("input", ""), "name": r.get("name") or "", "type": (r.get("type") or "").lower()} for r in rows]
        return sorted((m for m in out if m["input"]), key=lambda m: m["input"])

    def move_for(self, chara, inp):
        """the Dustloop move a concrete input belongs to ("236S" -> the "236S/H" row), or None"""
        for m in self.moves(chara):
            if m["input"] == inp or inp in expand(m["input"]):
                return m
        return None

    def describe(self, chara, inp):
        """what people read: "f.S", "Dash", "Bomb-Bomb Chocolat 214H" (everything but normals gets its name)"""
        if not inp:
            return ""
        m = self.move_for(chara, inp)
        if m and m["name"] and m["type"] != "normal":  # specials, supers, throws, Wild Assault, ...
            return f"{m['name']} {inp}"
        return inp

    # ---- the shipped table

    def shipped(self, chara):
        try:
            return json.loads((self.table_dir / f"{self.folder_name(chara)}.json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {}

    # ---- lookup

    @staticmethod
    def normal(action):
        m = NORMAL_RE.match(action)
        if not m:
            return None
        air, digit, letter, near_far = m.groups()
        button = BUTTON[letter]
        if air:
            return f"j.{'' if digit == '5' else digit}{button}"
        if near_far and digit == "5" and button == "S":
            return "c.S" if near_far == "Near" else "f.S"
        return f"{digit}{button}"

    @staticmethod
    def normal_actions(inp):
        """notation -> the action names it can be (the rule above backwards): "f.S" -> [NmlAtk5CFar], "2H" ->
        [NmlAtk2D], "5S" -> [NmlAtk5C, NmlAtk5CNear, NmlAtk5CFar], "j.2K" -> [NmlAtkAir2B]"""
        if inp in ("c.S", "f.S"):
            return ["NmlAtk5CNear" if inp == "c.S" else "NmlAtk5CFar"]
        m = re.fullmatch(r"(j\.)?([1-9])?([PKSHD])", inp)
        if not m:
            return []
        air, digit, button = m.group(1), m.group(2) or "5", m.group(3)
        base = f"NmlAtk{'Air' if air else ''}{digit}{LETTER[button]}"
        return [base, base + "Near", base + "Far"] if (button == "S" and digit == "5" and not air) else [base]

    def by_name(self, chara, action):
        """unique Dustloop move whose name has the same words as the action"""
        want = _words(action)
        hits = [m for m in self.moves(chara) if m["name"] and _words(m["name"]) == want]
        return hits[0]["input"] if len(hits) == 1 else None

    def lookup(self, chara, action):
        """(input, source) where source is table / rule / common / dustloop / learned, or (None, None)"""
        if not action:
            return None, None
        n = self.shipped(chara).get(action)
        if n:
            return n, "table"
        n = self.normal(action)
        if n:
            return n, "rule"
        if action in COMMON:
            return COMMON[action], "common"
        n = self.by_name(chara, action)
        if n:
            return n, "dustloop"
        n = self.learned.get(chara, {}).get(action)
        if n:
            return n, "learned"
        return None, None

    def actions_for(self, chara, inp, seen=()):
        """the action names that are this input: the normal rule backwards, the shipped and learned tables, and any
        `seen` action whose name looks it up to this input"""
        out = set(self.normal_actions(inp))
        for table in (self.shipped(chara), self.learned.get(chara, {})):
            out.update(a for a, n in table.items() if n == inp)
        out.update(a for a, n in COMMON.items() if n == inp)
        for a in seen:
            if self.lookup(chara, a)[0] == inp:
                out.add(a)
        # a finisher with no action of its own (214S~P~K): the game reuses the follow-up's action (214S~K)
        parts = inp.split("~")
        if not out and len(parts) > 2:
            return self.actions_for(chara, "~".join(parts[:1] + parts[-1:]), seen)
        return sorted(out)

    def table(self, chara, actions):
        """{action: {"notation", "source", "name", "label"}} for the given actions (notation None when unknown)"""
        out = {}
        for a in sorted(set(actions)):
            n, src = self.lookup(chara, a)
            m = self.move_for(chara, n) if n else None
            out[a] = {"notation": n, "source": src, "name": m["name"] if m else "",
                      "label": self.describe(chara, n) if n else a}
        return out

    # ---- learning from recordings

    def learn(self, chara, recordings):
        """Name actions from recordings: `recordings` is a list of per-frame lists of (action, numpad direction,
        button bits), facing-relative, one entry per frame. For each special (not a normal or common action) whose
        name no other source knows, the inputs just before it starts are matched with the character's Dustloop
        inputs; the input most occurrences agree on wins (at least 2 of 3)."""
        votes = {}
        specials = []
        for m in self.moves(chara):
            if m["type"] not in SPECIAL_TYPES:
                continue
            for inp in expand(m["input"]):
                p = parse_input(inp)
                if p:
                    specials.append((inp, p))
        for frames in recordings:
            named = {}  # action -> input, in this recording
            for i, (action, _d, _b) in enumerate(frames):
                if (i and frames[i - 1][0] == action) or not is_move(action) or self.normal(action):
                    continue
                # a follow-up (214S~K) starts straight out of the move before it
                before = frames[i - 1][0] if i else ""
                prev_move = (before, named.get(before)) if is_move(before) else None
                n, src = self.lookup(chara, action)
                known = n if src and src != "learned" else None
                guess = known or self._guess(specials, frames, i, prev_move)
                if guess:
                    named[action] = guess
                if not known and guess:
                    votes.setdefault(action, Counter())[guess] += 1
        learned = {}
        for action, c in votes.items():
            inp, n = c.most_common(1)[0]
            if n * 3 >= sum(c.values()) * 2:
                learned[action] = inp
        self.learned[chara] = learned
        return learned

    @staticmethod
    def _guess(specials, frames, i, prev_move):
        lo = max(0, i - 30)
        window = frames[lo:i + 1]
        dirs = [d for _a, d, _b in window]
        presses = []  # (frame index in window, button letter) for each new press
        for j in range(1, len(window)):
            new = window[j][2] & ~window[j - 1][2]
            for letter, bit in BUTTON_BITS.items():
                if new & bit:
                    presses.append((j, letter))
        recent = {b for j, b in presses if j >= len(window) - 10}
        # a follow-up of the move before it: X~B where X is that move's input and B was just pressed
        if prev_move and prev_move[1]:
            base = prev_move[1].split("~")
            for inp, (air, motion, button, follow) in specials:
                if follow and inp.split("~")[0] == base[0] and follow[-1] in recent and len(follow) == len(base):
                    return inp
        best = None
        for inp, (air, motion, button, follow) in specials:
            if follow or button not in recent:
                continue
            press_at = max(j for j, b in presses if b == button)
            seq = [d for d in dirs[:press_at + 1]]
            k = 0
            for d in seq:
                if k < len(motion) and d == int(motion[k]):
                    k += 1
            # the last motion direction may be held into the press; everything in order counts
            if k == len(motion) and (best is None or len(motion) > len(best[1])):
                best = (inp, motion)
        return best[0] if best else None


def is_move(action):
    """the events' rule for a move: any action not starting with CmnAct"""
    return bool(action) and not action.startswith("CmnAct")
