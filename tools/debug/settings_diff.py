"""Find where the game keeps a training option, from memory probes (the G key in training mode).

    G, change ONE option in the training menu (Guard: none -> all), G, change it back, G:
    python tools/debug/settings_diff.py probe_1.bin probe_2.bin probe_3.bin

Lists the 4-byte values that are the same in the first and third probe and different in the second: they changed
with the option and changed back. Anything else that moves on its own (timers, animation) rarely does both. With two
probes it lists everything that differs (noisier). Values that look like pointers are left out.

A fourth and fifth probe (another setting of the same option, then back) narrow it further: pass them all and only
offsets that follow the pattern in every pair are listed.

Options (before the files):
  --bytes      compare single bytes instead of 4-byte values (an option can share 4 bytes with something that moves)
  --distinct   the setting probes (2nd, 4th, ...) must also differ from each other: with Guard None, All, None,
               Random, None, a value that's the same for All and Random is an effect of guarding, not the option

Besides the big regions, a probe holds a page from every object the game state, REDGameCommon and the engine's first
64 KB point to ("@<address> (where the pointer was)"); those are matched across probes by address.
"""
import struct
import sys
from pathlib import Path


def read_probe(path):
    data = Path(path).read_bytes()
    if data[:8] != b"SFVPROB1":
        sys.exit(f"{path}: not a memory probe (SFVPROB1)")
    count, = struct.unpack_from("<I", data, 8)
    pos, regions = 12, {}
    for _ in range(count):
        name = data[pos:pos + 32].split(b"\0")[0].decode()
        key = name.split(" ")[0]  # pointer pages "@<address> (where)": matched by address alone
        size, = struct.unpack_from("<I", data, pos + 32)
        pages = size // 0x1000
        ok = data[pos + 36:pos + 36 + pages]
        body = data[pos + 36 + pages:pos + 36 + pages + size]
        regions.setdefault(key, (ok, body, name))
        pos += 36 + pages + size
    return regions


def pointerish(body, off):
    q = off & ~7
    if q + 8 > len(body):
        return False
    v, = struct.unpack_from("<Q", body, q)
    return 0x10000000000 <= v <= 0x7FFFFFFFFFFF


def main(argv=None):
    args = list(argv if argv is not None else sys.argv[1:])
    by_bytes = "--bytes" in args
    distinct = "--distinct" in args
    paths = [a for a in args if not a.startswith("--")]
    if len(paths) < 2:
        sys.exit(__doc__)
    width = 1 if by_bytes else 4
    probes = [read_probe(p) for p in paths]
    found = 0
    for key in probes[0]:
        parts = [p.get(key) for p in probes]
        if any(x is None for x in parts):
            continue
        name = parts[0][2]
        parts = [(ok, body) for ok, body, _ in parts]
        size = min(len(b) for _, b in parts)
        rows = []
        for off in range(0, size - width + 1, width):
            page = off // 0x1000
            if not all(ok[page] for ok, _ in parts):
                continue
            vals = [b[off] if by_bytes else struct.unpack_from("<I", b, off)[0] for _, b in parts]
            if any(pointerish(b, off) for _, b in parts):
                continue
            if len(vals) == 2:
                hit = vals[0] != vals[1]
            else:
                # A B A (B' A ...): every odd probe equals the first, every even one differs from it
                hit = all(v == vals[0] for v in vals[0::2]) and all(v != vals[0] for v in vals[1::2])
                if hit and distinct:
                    settings = vals[1::2]
                    hit = len(set(settings)) == len(settings)
            if hit:
                rows.append((off, vals))
        if rows:
            print(f"\n{name}: {len(rows)} candidate(s)")
            for off, vals in rows[:100]:
                if by_bytes:
                    print(f"  +0x{off:06X}  " + "  ".join(f"{v:#04x} ({v})" for v in vals))
                else:
                    print(f"  +0x{off:06X}  " + "  ".join(f"{v:#010x} ({struct.unpack('<i', struct.pack('<I', v))[0]})" for v in vals))
            if len(rows) > 100:
                print(f"  ... {len(rows) - 100} more")
            found += len(rows)
    if not found:
        print("No candidates: the option isn't in these regions, or it was changed in more than one probe.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
