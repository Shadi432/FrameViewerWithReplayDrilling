"""Move files (tools/companion/movefile.py): Eddienput reading (checked against eddie.js), the first draft, the
checks, and what the app gets. Run: python3 tests/companion/movefile_test.py"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "companion"))
import movefile  # noqa: E402

# the same frames as the app's Eddienput player (eddie.js), trailing empty frames dropped
INPUTS = ["P", "2+K", "2 3 6+S", "[6] D ]6[", "[4] D ]4[", "6 W2 6+P", "[2] W3 ]2[+[8] K ]8[", "2 1 4+H", "6 2 3+S",
          "4+Dash", "S+RC", "2 3 6 2 3 6+S"]
js = (f"const e=require('{ROOT}/tools/companion/static/eddie.js');"
      f"for (const t of {json.dumps(INPUTS)}) {{ const f=e.playFirst(e.parse(t)); while(f.length&&!f[f.length-1]) f.pop(); console.log(JSON.stringify(f)); }}")
want = [json.loads(x) for x in subprocess.run(["node", "-e", js], capture_output=True, text=True, check=True).stdout.split()]
for text, w in zip(INPUTS, want):
    assert movefile.eddie_frames(text) == w, (text, movefile.eddie_frames(text), w)
assert movefile.eddie_frames("[6] D ]6[") == [0x8, 0x108]
for bad in ("6+Q", "W", "Wx"):
    try:
        movefile.eddie_frames(bad)
        raise AssertionError(bad)
    except ValueError:
        pass
# writing back
for frames in ([0x8, 0x108], [0x4, 0x104], [0x2, 0xA, 0x48], [0x10], [0x22]):
    assert movefile.eddie_frames(movefile.eddie_text(frames)) == frames, frames
assert movefile.eddie_text([0x8, 0x108]) == "[6] D ]6["
assert [movefile.input_for_name(n) for n in ("5K", "2K", "6P", "236S", "632146H", "c.S", "6D or 4D", "4D", "214S~K")] == \
    ["K", "2+K", "6+P", "2 3 6+S", "6 3 2 1 4 6+H", "S", "[6] D ]6[", "[4] D ]4[", ""]

# the first draft from a measurement
measured = {"moves": {
    "5P": {"frames": [0x10], "hit": {"valid": True, "cancels": {"2K": {"first": 9, "last": 14}, "special": {"first": 5, "last": 17}}},
           "block": {"valid": True, "cancels": {"special": {"first": 5, "last": 17}}}, "whiff": {"valid": True, "cancels": {}}},
    "236S": {"frames": [0x2, 0xA, 0x48], "hit": {"valid": False, "note": "never connected"}, "block": {"valid": True, "cancels": {}},
             "whiff": {"valid": True, "cancels": {}}},
    "6D or 4D": {"frames": [0x108], "hit": {"valid": True, "cancels": {}}},
}}
plan = {"moves": [{"name": "5P"}, {"name": "236S"}, {"name": "2K"}], "manual": [{"name": "236236S", "why": "super"}, {"name": "6D or 4D", "why": "throw"}]}
data, added = movefile.seed("Johnny", measured, plan)
assert added == ["5P", "236S", "6D or 4D", "236236S"], added
assert data["moves"]["5P"]["cancels"] == [{"into": "2K", "hit": {"first": 9, "last": 14}, "draft": True},
                                         {"into": "special", "hit": {"first": 5, "last": 17}, "block": {"first": 5, "last": 17}, "draft": True}]
assert data["moves"]["236S"]["test"] == "hit: never connected"
assert data["moves"]["6D or 4D"]["input"] == "[6] D ]6[" and data["moves"]["6D or 4D"]["test"].startswith("throw: test by hand")
assert data["moves"]["236236S"] == {"input": "2 3 6 2 3 6+S", "cancels": [], "test": "super: test by hand"}
# the layout reads back the same, a cancel per line
text = movefile.dumps(data)
assert json.loads(text) == data and '        {"into": "2K", "hit": {"first": 9, "last": 14}, "draft": true},' in text
# run again: what's there is kept exactly
data["moves"]["5P"]["cancels"] = [{"into": "2K", "hit": {"first": 9, "last": 13}, "block": {"first": 9, "last": 13}}]
again, added2 = movefile.seed("Johnny", measured, plan, json.loads(movefile.dumps(data)))
assert added2 == [] and again["moves"]["5P"]["cancels"] == [{"into": "2K", "hit": {"first": 9, "last": 13}, "block": {"first": 9, "last": 13}}]

# a blank file from a plan (no measurement): inputs, follow-ups with a note, supers and throws to test, edits kept
bplan = {"moves": [{"name": "5P", "frames": [0x10]}, {"name": "236S", "frames": [0x2, 0xA, 0x48]}],
         "followups": [{"name": "5HH", "kind": "followup", "frames": [0x80], "after": "5H"}, {"name": "jump", "kind": "jump", "frames": [0x1]}],
         "manual": [{"name": "632146H", "why": "super"}]}
b, badd = movefile.blank("Elphelt", bplan)
assert badd == ["5P", "236S", "5HH", "632146H"], badd
assert b["moves"]["236S"] == {"input": "2 3 6+S", "cancels": []} and b["moves"]["5HH"]["input"] == "H" and "out of 5H" in b["moves"]["5HH"]["notes"]
assert b["moves"]["632146H"]["test"] == "super: test by hand"
b["moves"]["5P"]["cancels"] = [{"into": "5K", "hit": {"first": 8, "last": 12}}]
b2, badd2 = movefile.blank("Elphelt", bplan, json.loads(movefile.dumps(b)))
assert badd2 == [] and b2["moves"]["5P"]["cancels"] == [{"into": "5K", "hit": {"first": 8, "last": 12}}]
assert movefile.check(b2)[0] == []

# checks
errors, notes = movefile.check(again, ["5P", "2K", "236S", "236236S", "6D or 4D"], measured, ["5P", "236S", "2K"])
assert errors == [], errors
assert "5P xx 2K: hit 9-13, the measurer saw 9-14" in notes, notes
assert "not in the file yet: 2K" in notes and any(n.startswith("236236S: to test") for n in notes)
broken = {"moves": {"5P": {"input": "5+Q", "cancels": [{"into": "2X", "hit": {"first": 14, "last": 9}}, {"into": "2K", "blok": [1, 2]},
                                                       {"into": "2K", "hit": {"first": 1, "last": 2}}], "note": ""}}}
errors, _ = movefile.check(broken, ["5P", "2K"])
for want_err in ('unknown field "note"', 'unknown input "Q"', "2X isn't one of", "hit should be {\"first\": ..., \"last\": ...}",
                 'unknown field "blok"', "no hit, block or whiff window", "listed twice"):
    assert any(want_err in e for e in errors), (want_err, errors)
# a window that isn't {"first", "last"} (an old [first, last] list included) is an error, and the app leaves it out
old = {"moves": {"5P": {"input": "P", "cancels": [{"into": "2K", "hit": [9, 13]}]}}}
assert any('hit should be {"first"' in e for e in movefile.check(old, ["5P", "2K"])[0])
assert movefile.merge(None, old)["5P"]["hit"]["cancels"] == {}

with tempfile.TemporaryDirectory() as d:
    p = Path(d) / "Johnny.json"
    p.write_text('{"character": "Johnny", "moves": {\n  "5P": {"input": "P",}\n}}', encoding="utf-8")
    try:
        movefile.load(p)
        raise AssertionError("bad JSON read")
    except movefile.MoveFileError as e:
        assert "Johnny.json line 2" in str(e), e
    assert movefile.load(Path(d) / "nobody.json") is None

# what the app gets: the file's cancels replace the measured ones; drafts marked; file-only moves have no frame data
merged = movefile.merge({"moves": {"5P": {"hit": {"valid": True, "raw": {"actionable": 22}, "cancels": {"6P": {"first": 1, "last": 2}}}}}},
                        {"moves": {"5P": {"input": "P", "cancels": [{"into": "2K", "hit": {"first": 9, "last": 13}, "draft": True}]},
                                   "6D or 4D": {"input": "[6] D ]6[", "cancels": []}}})
assert merged["5P"]["hit"]["cancels"] == {"2K": {"first": 9, "last": 13, "draft": True}} and merged["5P"]["hit"]["raw"]["actionable"] == 22
assert merged["5P"]["block"] == {"valid": False, "note": "no frame data", "hand": True, "cancels": {}}
assert merged["6D or 4D"]["input_frames"] == [0x8, 0x108] and merged["6D or 4D"]["hit"]["hand"]
assert movefile.merge({"moves": {"2K": {"hit": {"valid": True}}}}, None) == {"2K": {"hit": {"valid": True}}}
# the app server: measured frame data + the move file's cancels; a broken file is reported, not fatal (Sol: nothing shipped)
import server  # noqa: E402
with tempfile.TemporaryDirectory() as d:
    root, mv = Path(d) / "library", Path(d) / "moves"
    (root / "movedata").mkdir(parents=True)
    mv.mkdir()
    (root / "movedata" / "Sol.json").write_text(json.dumps({"moves": {"5P": {"hit": {"valid": True, "raw": {"actionable": 22}, "cancels": {}}}}}))
    movefile.MOVES_DIR = mv
    lib = server.Library(root)
    got = lib.movedata(0)
    assert got["move_file"] is False and got["moves"]["5P"]["hit"]["raw"]["actionable"] == 22, got
    (mv / "Sol.json").write_text(movefile.dumps({"character": "Sol", "moves": {"5P": {"input": "P", "cancels": [{"into": "2K", "hit": {"first": 9, "last": 13}}]}}}))
    got = lib.movedata(0)
    assert got["move_file"] and got["moves"]["5P"]["hit"]["cancels"] == {"2K": {"first": 9, "last": 13}} and got["moves"]["5P"]["hit"]["raw"], got
    (mv / "Sol.json").write_text("{oops")
    got = lib.movedata(0)
    assert "Sol.json line 1" in got["move_file_error"] and got["moves"]["5P"]["hit"]["raw"], got
    assert lib.movedata(1) is None  # Ky: nothing shipped or measured
print("movefile ok")
