"""What the rebuild leaves different: compare a character's memory between two reps, or against a recording.

    python tools/debug/memory_diff.py drift_<time>_<situation>.bin
        this rep against the previous one, for both characters. A difference here was left over from before the
        rebuild (the rebuild writes the same values every rep), so it's a field the rebuild doesn't put back.

    python tools/debug/memory_diff.py drift_<time>_<situation>.bin --recording raw_<time>.bin --frame 3526
        this rep against an F10 recording of the replay at the start frame (the game frame of offset 0 in the
        situation's context.csv). A difference here is something the rebuild doesn't restore from the recording.
        The recording's side for each character is matched by character ID.

Drift dumps write the .bin beside the .csv (docs/DEBUGGING.md): both characters' memory just after the rebuild, this
rep and the previous one. Differences are listed per 4 bytes, with the field name from
StriveFrameData/include/arcsys.h where it's known. Values that look like pointers differ every battle and are left
out unless --pointers is given.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

ARCSYS_H = Path(__file__).resolve().parents[2] / "StriveFrameData" / "include" / "arcsys.h"
CHARA_ID = 0x4E  # asw_entity::chara_id (one byte)


def read_snapshots(path):
    data = Path(path).read_bytes()
    if data[:8] != b"SFVSNAP1":
        sys.exit(f"{path}: not a drift dump snapshot (SFVSNAP1)")
    count, = struct.unpack_from("<I", data, 8)
    pos, out = 12, {}
    for _ in range(count):
        label = data[pos:pos + 16].split(b"\0")[0].decode()
        size, = struct.unpack_from("<I", data, pos + 16)
        out[label] = data[pos + 20:pos + 20 + size]
        pos += 20 + size
    return out


def read_recording(path, frame):
    """the p1_player and p2_player regions of an F10 raw recording (framedump.cpp) at game frame `frame`"""
    f = Path(path).open("rb")
    if f.read(8)[:7] != b"SFVRAW1":
        sys.exit(f"{path}: not an F10 raw recording (SFVRAW1)")
    count, = struct.unpack("<I", f.read(4))
    regions = []
    for _ in range(count):
        rid, size = struct.unpack("<BI", f.read(5))
        name = f.read(32).split(b"\0")[0].decode()
        regions.append({"name": name, "size": size, "data": bytearray(size), "ok": False})
    while True:
        head = f.read(12)
        if len(head) < 12:
            break
        magic, rec_frame, _row = struct.unpack("<IiI", head)
        if magic != 0x52465246:
            sys.exit(f"{path}: broken record")
        for r in regions:
            _rid, ok, changes = struct.unpack("<BBI", f.read(6))
            body = f.read(changes * 8)
            if not ok:
                r["ok"] = False
                continue
            if not r["ok"]:  # a full record follows a failed read: only non-zero values are written
                r["data"][:] = bytes(r["size"])
            for i in range(changes):
                off, val = struct.unpack_from("<II", body, i * 8)
                if off + 4 <= r["size"]:
                    struct.pack_into("<I", r["data"], off, val)
            r["ok"] = True
        if rec_frame == frame:
            return {r["name"]: bytes(r["data"]) for r in regions if r["ok"]}
    sys.exit(f"{path}: no record at game frame {frame}")


def field_names():
    """offset -> name for asw_entity and asw_player fields (asw_player's offsets are from the object start too)"""
    names = {}
    try:
        text = ARCSYS_H.read_text(encoding="utf-8")
    except OSError:
        return names
    for cls in ("asw_entity", "asw_player"):
        m = re.search(r"^class " + cls + r"\s*(?::[^{;]*)?\{(.*?)\n\};", text, re.S | re.M)
        if not m:
            continue
        for fm in re.finditer(r"(?:ARRAY_FIELD|BIT_FIELD|FIELD)\(\s*(0x[0-9A-Fa-f]+)\s*,[^;\n]*?,\s*(\w+)\s*\)", m.group(1)):
            off = int(fm.group(1), 16)
            names.setdefault(off, fm.group(2))
    return names


# the action-state flag words the rebuild writes (action_set.cpp applySide; flags0-4 in drift dumps)
EXTRA = {0x1B4: "flags0 (rebuilt)", 0x1B8: "flags1 (rebuilt)", 0x1C8: "flags2 (rebuilt)", 0x398: "flags3 (rebuilt)",
         0x3A0: "flags4 (rebuilt)"}


def label(off, names):
    """the field at exactly this offset (sizes aren't known, so nothing is guessed for the bytes after a field)"""
    return EXTRA.get(off) or names.get(off, "")


def looks_like_pointer(buf, off):
    q = off & ~7
    if q + 8 > len(buf):
        return False
    v, = struct.unpack_from("<Q", buf, q)
    return 0x10000000000 <= v <= 0x7FFFFFFFFFFF


def diff(a, b, names, pointers, limit):
    n = min(len(a), len(b))
    rows = []
    for off in range(0, n - 3, 4):
        x, = struct.unpack_from("<I", a, off)
        y, = struct.unpack_from("<I", b, off)
        if x == y:
            continue
        if not pointers and (looks_like_pointer(a, off) or looks_like_pointer(b, off)):
            continue
        rows.append((off, x, y))
    for off, x, y in rows[:limit]:
        sx, sy = struct.unpack("<ii", struct.pack("<II", x, y))
        print(f"  +0x{off:05X}  {label(off, names):<28} {x:#010x} ({sx:>11})   {y:#010x} ({sy:>11})")
    if len(rows) > limit:
        print(f"  ... {len(rows) - limit} more (--limit)")
    return len(rows)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("snapshot", help="drift_<time>_<situation>.bin from the library's debug folder")
    ap.add_argument("--recording", help="an F10 raw_<time>.bin of the replay")
    ap.add_argument("--frame", type=int, help="the game frame to compare with (offset 0 in context.csv)")
    ap.add_argument("--pointers", action="store_true", help="also list values that look like pointers")
    ap.add_argument("--limit", type=int, default=200, help="rows per character (default 200)")
    args = ap.parse_args(argv)
    snaps = read_snapshots(args.snapshot)
    names = field_names()
    if args.recording:
        if args.frame is None:
            sys.exit("--recording needs --frame (the game frame of offset 0 in the situation's context.csv)")
        rec = read_recording(args.recording, args.frame)
        for who in ("you", "opp"):
            mine = snaps.get(f"this/{who}")
            if not mine:
                continue
            side = next((k for k in ("p1_player", "p2_player") if k in rec and rec[k][CHARA_ID] == mine[CHARA_ID]), None)
            if side is None:
                print(f"{who}: character {mine[CHARA_ID]} isn't in the recording")
                continue
            print(f"\n{who} (recording {side[:2].upper()}): this rep's memory as rebuilt, then the recording's")
            n = diff(mine, rec[side], names, args.pointers, args.limit)
            print(f"  {n} difference(s)")
        return 0
    for who in ("you", "opp"):
        a, b = snaps.get(f"this/{who}"), snaps.get(f"previous/{who}")
        if not a or not b:
            print(f"{who}: needs this rep and the previous one in the dump (the first rep after loading has no previous)")
            continue
        print(f"\n{who}: this rep's memory as rebuilt, then the previous rep's")
        n = diff(a, b, names, args.pointers, args.limit)
        print(f"  {n} difference(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
