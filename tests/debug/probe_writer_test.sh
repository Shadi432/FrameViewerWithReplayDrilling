#!/usr/bin/env bash
# Builds StriveFrameData/src/probe_writer.cpp with probe_writer_test.cpp under AddressSanitizer, runs it on fake
# memory, and reads the probe back with tools/debug/settings_diff.py.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
out="$(mktemp -d)"
g++ -std=c++20 -g -fsanitize=address -I"$root/StriveFrameData/include" \
  "$root/StriveFrameData/src/probe_writer.cpp" "$here/probe_writer_test.cpp" -o "$out/probe_writer_test"
"$out/probe_writer_test" "$out" > /dev/null
python3 - "$out/probe_test.bin" "$root/tools/debug" <<'PY'
import struct, sys
sys.path.insert(0, sys.argv[2])
import settings_diff
p = settings_diff.read_probe(sys.argv[1])
pages = {k: v for k, v in p.items() if k.startswith("@")}
names = [v[2] for v in pages.values()]
markers = sorted(struct.unpack_from("<I", v[1], 0)[0] for v in pages.values())
assert {"game_state", "game_common", "engine", "state", "p1", "p2"} <= set(p), list(p)[:7]
assert all(p["p1"][0]) and struct.unpack_from("<I", p["p1"][1], 0x10000)[0] == 4242  # P1 whole
assert not any(p["p2"][0])                                                        # no P2: nothing read
assert len(pages) == 304, len(pages)                       # 300 + REDGameCommon's + the engine's two + one two steps out
assert 9 not in markers and 7 in markers and 8 in markers  # past 64 KB of the engine: not followed
assert 77 in markers and 99 not in markers                 # a second step only through REDGameCommon
assert sum("(gc2+0x40)" in n for n in names) == 1
assert sum("(gs+" in n for n in names) == 300 and sum("(gc+0x1a8)" in n for n in names) == 1
assert sum("(eng+0x20)" in n for n in names) == 1
print("probe writer ok")
PY
