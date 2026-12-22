"""tools/debug/settings_diff.py on made-up probes: an option that goes 0 -> 2 -> 0 is found; a timer counting up, a
pointer that changes and an unreadable region are not."""
import contextlib
import io
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "debug"))
import settings_diff  # noqa: E402


def probe(path, option, timer, pointer, where="game+0x8"):
    engine = bytearray(0x3000)
    struct.pack_into("<I", engine, 0x2040, option)
    struct.pack_into("<I", engine, 0x10, timer)
    struct.pack_into("<Q", engine, 0x100, pointer)
    state = bytearray(0x1000)
    with open(path, "wb") as w:
        # a pointer page: the same object, reached through a different pointer in each probe
        page = bytearray(0x1000)
        struct.pack_into("<I", page, 0x30, option + 10)
        w.write(b"SFVPROB1" + struct.pack("<I", 3))
        for name, body, ok in (("engine", engine, b"\1\1\1"), ("state", state, b"\0"), (f"@1f2a3b4c5d0 ({where})", page, b"\1")):
            w.write(name.encode().ljust(32, b"\0") + struct.pack("<I", len(body)) + ok + bytes(body))


def main():
    d = Path(tempfile.mkdtemp())
    probe(d / "1.bin", 0, 100, 0x7FF6_0000_1000)
    probe(d / "2.bin", 2, 160, 0x7FF6_0000_2000, where="engi+0x10")
    probe(d / "3.bin", 0, 220, 0x7FF6_0000_1000)
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        settings_diff.main([str(d / n) for n in ("1.bin", "2.bin", "3.bin")])
    t = out.getvalue()
    assert "+0x002040" in t and "+0x000010" not in t and "+0x000100" not in t and "state" not in t, t
    assert "@1f2a3b4c5d0 (game+0x8): 1 candidate" in t and "+0x000030" in t, t  # matched by address
    # --bytes --distinct: an option byte going 0, 1, 0, 4, 0 is found; an effect flag 0, 1, 0, 1, 0 is not
    for i, (opt, flag) in enumerate([(0, 0), (1, 1), (0, 0), (4, 1), (0, 0)]):
        engine = bytearray(0x1000)
        engine[0x21] = opt
        engine[0x40] = flag
        with open(d / f"b{i}.bin", "wb") as w:
            w.write(b"SFVPROB1" + struct.pack("<I", 1) + b"engine".ljust(32, b"\0") + struct.pack("<I", 0x1000) + b"\1" + bytes(engine))
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        settings_diff.main(["--bytes", "--distinct"] + [str(d / f"b{i}.bin") for i in range(5)])
    t = out.getvalue()
    assert "+0x000021" in t and "+0x000040" not in t, t
    print("settings_diff ok")


if __name__ == "__main__":
    main()
