// See probe_writer.h. No game or UE4SS headers, so tests/debug/probe_writer_test.sh compiles it on its own.
#include "probe_writer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#ifdef _MSC_VER
#include <excpt.h> // EXCEPTION_EXECUTE_HANDLER for copyPage's __except
#endif
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

// copy n bytes a page at a time; pages that can't be read stay zero and are marked in `ok` (one byte per page)
constexpr size_t PAGE = 0x1000;
bool copyPage(void *dst, const void *src) {
#ifdef _MSC_VER
  __try {
    memcpy(dst, src, PAGE);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
#else
  memcpy(dst, src, PAGE);
  return true;
#endif
}

// probe_<time>.bin: "SFVPROB1", a region count, then per region a 32-byte name, its size, one ok byte per page, and
// its bytes (tools/debug/settings_diff.py).
// The four big regions first. Then one step out: every value in the game state object, the REDGameCommon object and
// the engine's first 64 KB that looks like a pointer to readable memory gets a page copied from where it points,
// named by its address and where the first pointer to it was ("@1f2a3b4c5d0 (gc+0x1a8)"), so the same object lines
// up across probes (20 Dec 2026: the training options weren't in the big regions themselves).
constexpr size_t MAX_POINTER_PAGES = 8000;   // one step out: about 32 MB per probe at most
constexpr size_t MAX_SECOND_PAGES = 12000;
constexpr size_t PLAYER_BYTES = 0x11000;     // a character object (0x109A0, action_set.h) rounded up to pages   // two steps out from REDGameCommon: about 48 MB more at most

struct ProbeRegion {
  std::string name;
  std::vector<uint8_t> ok, bytes;
};

ProbeRegion probeRegion(std::string name, const void *at, size_t size) {
  ProbeRegion r{std::move(name), std::vector<uint8_t>(size / PAGE, 0), std::vector<uint8_t>(size, 0)};
  if (at) {
    for (size_t p = 0; p < r.ok.size(); ++p) r.ok[p] = copyPage(r.bytes.data() + p * PAGE, static_cast<const uint8_t *>(at) + p * PAGE) ? 1 : 0;
  }
  return r;
}

} // namespace

std::wstring probewriter::write(const std::filesystem::path &dir, const std::string &stamp, const void *game_state,
                               const void *game_common, const void *engine, const void *state) {
  std::vector<ProbeRegion> regions;
  regions.push_back(probeRegion("game_state", game_state, 0x40000));
  regions.push_back(probeRegion("game_common", game_common, 0x40000));
  regions.push_back(probeRegion("engine", engine, 0x100000));
  regions.push_back(probeRegion("state", state, 0x10000));
  // both characters whole (the engine's players[i].entity, +0x8 and +0x1A0): a character's own resources (Happy Chaos's
  // bullets, his curse on the opponent) are past the single page the pointer pages give (20 Dec 2026)
  for (int side = 0; side < 2; ++side) {
    uint64_t player = 0;
    std::memcpy(&player, regions[2].bytes.data() + (side ? 0x1A0 : 0x8), 8);
    regions.push_back(probeRegion(side ? "p2" : "p1", reinterpret_cast<const void *>(player), PLAYER_BYTES));
  }

  // Each step goes into its own list, read from the step before: adding to a list while reading it through a
  // reference moves it (that crashed the game on 20 Dec 2026). Pages are named by address so the same object lines
  // up across probes even if the order of pointers changed; `seen` keeps each object once.
  std::set<uintptr_t> seen;
  const auto follow = [&](const ProbeRegion &from, size_t limit, const std::string &tag, std::vector<ProbeRegion> &into, size_t cap) {
    for (size_t off = 0; off + 8 <= limit && into.size() < cap; off += 8) {
      if (!from.ok[off / PAGE]) continue;
      uint64_t v = 0;
      std::memcpy(&v, from.bytes.data() + off, 8);
      if (v < 0x10000000000ull || v > 0x7FFFFFFFFFFFull || (v & 7) != 0) continue; // user-mode, 8-aligned
      if (!seen.insert(static_cast<uintptr_t>(v)).second) continue;
      ProbeRegion target = probeRegion(std::format("@{:x} ({}+0x{:x})", v, tag, off), reinterpret_cast<const void *>(v), PAGE);
      if (target.ok[0]) into.push_back(std::move(target));
    }
  };
  // one step out from the game state, REDGameCommon and the engine's first 64 KB
  std::vector<ProbeRegion> first;
  size_t gc_first_begin = 0, gc_first_end = 0;
  static const char *const SHORT[] = {"gs", "gc", "eng"};
  for (size_t root = 0; root < 3; ++root) {
    const ProbeRegion &r = regions[root];
    if (root == 1) gc_first_begin = first.size();
    follow(r, root == 2 ? std::min<size_t>(r.bytes.size(), 0x10000) : r.bytes.size(), SHORT[root], first, MAX_POINTER_PAGES);
    if (root == 1) gc_first_end = first.size();
  }
  // a second step from the pages REDGameCommon points to (20 Dec 2026: the training options weren't one step out)
  std::vector<ProbeRegion> second;
  for (size_t i = gc_first_begin; i < gc_first_end && second.size() < MAX_SECOND_PAGES; ++i)
    follow(first[i], PAGE, "gc2", second, MAX_SECOND_PAGES);
  for (auto &page : first) regions.push_back(std::move(page));
  for (auto &page : second) regions.push_back(std::move(page));

  const auto path = dir / ("probe_" + stamp + ".bin");
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return L"";
  f.write("SFVPROB1", 8);
  const uint32_t count = static_cast<uint32_t>(regions.size());
  f.write(reinterpret_cast<const char *>(&count), 4);
  for (const auto &r : regions) {
    char name[32] = {};
    std::memcpy(name, r.name.data(), std::min(sizeof(name) - 1, r.name.size()));
    const uint32_t size = static_cast<uint32_t>(r.bytes.size());
    f.write(name, sizeof(name));
    f.write(reinterpret_cast<const char *>(&size), 4);
    f.write(reinterpret_cast<const char *>(r.ok.data()), static_cast<std::streamsize>(r.ok.size()));
    f.write(reinterpret_cast<const char *>(r.bytes.data()), static_cast<std::streamsize>(r.bytes.size()));
  }
  return path.filename().wstring();
}

