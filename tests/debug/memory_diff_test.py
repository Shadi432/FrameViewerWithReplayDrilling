"""tools/debug/memory_diff.py on made-up snapshots and a made-up F10 recording."""
import contextlib
import io
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "debug"))
import memory_diff  # noqa: E402

SIZE = 0x400


def player(chara, action_time, pos_x, pointer=0x7FF6_1234_5678):
    b = bytearray(SIZE)
    b[0x4E] = chara
    struct.pack_into("<i", b, 0x1CC, action_time)
    struct.pack_into("<i", b, 0x3B0, pos_x)
    struct.pack_into("<Q", b, 0x2C8, pointer)  # asw_entity::opponent
    return bytes(b)


def write_snap(path, blocks):
    with open(path, "wb") as w:
        w.write(b"SFVSNAP1" + struct.pack("<I", len(blocks)))
        for name, data in blocks:
            w.write(name.encode().ljust(16, b"\0") + struct.pack("<I", len(data)) + data)


def write_raw(path, frames):
    """frames: [(game_frame, p1 bytes, p2 bytes)], written as full records of non-zero dwords"""
    with open(path, "wb") as w:
        w.write(b"SFVRAW1\0" + struct.pack("<I", 2))
        for rid, name in ((0, b"p1_player"), (1, b"p2_player")):
            w.write(struct.pack("<BI", rid, SIZE) + name.ljust(32, b"\0"))
        prev = [bytes(SIZE), bytes(SIZE)]
        for row, (frame, p1, p2) in enumerate(frames):
            w.write(struct.pack("<IiI", 0x52465246, frame, row))
            for rid, cur in enumerate((p1, p2)):
                changes = [(o, struct.unpack_from("<I", cur, o)[0]) for o in range(0, SIZE, 4)
                           if cur[o:o + 4] != prev[rid][o:o + 4]]
                w.write(struct.pack("<BBI", rid, 1, len(changes)))
                for o, v in changes:
                    w.write(struct.pack("<II", o, v))
                prev[rid] = cur


def run(args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        memory_diff.main(args)
    return out.getvalue()


def main():
    d = Path(tempfile.mkdtemp())
    you, opp = player(24, 3, 1000, 0x7FF6_0000_1000), player(25, 9, 5000)
    # the previous rep left action time 4 behind on you and a different pointer: one difference, the pointer hidden
    write_snap(d / "s.bin", [("this/you", you), ("this/opp", opp), ("previous/you", player(24, 4, 1000, 0x7FF6_0000_2000)),
                             ("previous/opp", opp)])
    t = run([str(d / "s.bin")])
    assert "+0x001CC  action_time" in t and t.count("difference(s)") == 2, t
    assert "1 difference(s)" in t and "0 difference(s)" in t, t
    assert "+0x002C8" not in t, t                       # pointers left out
    assert "+0x002C8" in run([str(d / "s.bin"), "--pointers"])
    # against a recording: sides matched by character ID (the recording has them the other way round)
    write_raw(d / "raw.bin", [(100, player(25, 1, 0), player(24, 1, 0)), (101, opp, player(24, 3, 1200, 0x7FF6_0000_1000))])
    t = run([str(d / "s.bin"), "--recording", str(d / "raw.bin"), "--frame", "101"])
    assert "you (recording P2)" in t and "opp (recording P1)" in t, t
    assert "+0x003B0  pos_x" in t and "1200" in t, t   # you: position differs from the recording
    print("memory_diff ok")


if __name__ == "__main__":
    main()
