"""The cancel-labelling CLI (tools/movedata/label_cancel.py) and the notation lists (make_notation.py).
Run: python3 tests/companion/label_cancel_test.py"""
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "companion"))
sys.path.insert(0, str(ROOT / "tools" / "movedata"))
import label_cancel  # noqa: E402
import make_notation  # noqa: E402
import movefile  # noqa: E402
from names import Names  # noqa: E402

# the notation list: every expanded Dustloop notation, follow-ups with the move they come out of, back throw added
el = make_notation.notation_list(Names(), "Elphelt")
by = {m["notation"]: m for m in el["moves"]}
assert by["214S~S"]["follow_up_of"] == "214S" and by["214S~P~K"]["follow_up_of"] == "214S~P"
assert "236S" in by and "236H" in by and "4D" in by and "c.S" in by and "follow_up_of" not in by["236S"]

notation = el["moves"]
never = lambda q, o: (_ for _ in ()).throw(AssertionError("asked: " + q))  # noqa: E731
# what a press during a move is: its follow-up first (a rekka), else the move of its own with that input
assert label_cancel.resolve("214S", "S", notation, never)[0] == "214S~S"
assert label_cancel.resolve("214S", "~S", notation, never)[0] == "214S~S"
assert label_cancel.resolve("214S~P", "K", notation, never)[0] == "214S~P~K"
assert label_cancel.resolve("5P", "236S", notation, never)[0] == "236S"
assert label_cancel.resolve("5P", "K", notation, never)[0] == "5K"
assert label_cancel.resolve("5P", "special", notation, never)[0] == "special"
assert label_cancel.resolve("5P", "S", notation, lambda q, o: "c.S")[0] == "c.S"  # S alone: c.S or f.S, asked
try:
    label_cancel.resolve("5P", "237S", notation, never)
    raise AssertionError("a made-up move was accepted")
except label_cancel.Stop as e:
    assert "isn't one of the moves" in str(e) and "236S" in str(e), e
assert label_cancel.parse_window("13 43") == {"first": 13, "last": 43} == label_cancel.parse_window("13-43")
assert label_cancel.parse_window("7") == {"first": 7, "last": 7} and label_cancel.parse_window("") is None
for bad in ("43 13", "0 5", "a b"):
    try:
        label_cancel.parse_window(bad)
        raise AssertionError(bad)
    except ValueError:
        pass

with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    (d / "Elphelt.json").write_text(movefile.dumps({"character": "Elphelt", "moves": {
        "214S": {"input": "2 1 4+S", "cancels": []}, "236S": {"input": "2 3 6+S", "cancels": []}}}), encoding="utf-8")

    def run(argv, answers):
        said = []
        it = iter(answers)
        code = label_cancel.main(argv + ["--moves-dir", str(d)], read=lambda q: next(it), out=said.append)
        return code, said, json.loads((d / "Elphelt.json").read_text(encoding="utf-8"))

    # asked: S during 214S is 214S~S; first frame then last, per context; a last frame before the first is asked again;
    # Enter for a context it can't cancel on; Enter ends
    code, said, data = run(["--character", "Elphelt", "--move", "214S"], ["S", "13", "43", "x", "13", "5", "43", "", ""])
    assert code == 0, said
    assert data["moves"]["214S"]["cancels"] == [{"into": "214S~S", "hit": {"first": 13, "last": 43}, "block": {"first": 13, "last": 43}}]
    # the follow-up joined the file with the input pressed for it
    assert data["moves"]["214S~S"]["input"] == "S" and "out of 214S" in data["moves"]["214S~S"]["notes"]
    assert sum("a frame number" in x for x in said) == 2, said
    # flags: no questions; the same cancel again replaces the line
    code, said, data = run(["--character", "Elphelt", "--move", "214S", "--input", "S", "--hit", "14-40", "--block", "-", "--whiff", "-"], [])
    assert code == 0 and data["moves"]["214S"]["cancels"] == [{"into": "214S~S", "hit": {"first": 14, "last": 40}}], said
    assert any("replacing" in x for x in said)
    # a move that isn't the character's, and no notation list: said, nothing written
    code, said, _ = run(["--character", "Elphelt", "--move", "999P"], [])
    assert code == 1 and "isn't one of Elphelt's moves" in said[-1]
    code, said, _ = run(["--character", "Elphelt", "--move", "214S", "--notation-dir", str(d / "none")], [])
    assert code == 1 and "make_notation.py Elphelt" in said[-1]
print("label_cancel ok")
