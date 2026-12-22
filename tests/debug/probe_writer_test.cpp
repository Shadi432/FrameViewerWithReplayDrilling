// probewriter::write on fake memory: roots holding pointers to real pages. Built with AddressSanitizer by
// probe_writer_test.sh, which also checks the file it writes. (20 Dec 2026: following pointers while appending to the
// region list read a moved root and crashed the game; ASan reports that as heap-use-after-free.)
#include "probe_writer.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  std::vector<uint8_t> gs(0x40000), gc(0x40000), eng(0x100000), st(0x10000);
  std::vector<void *> pages;
  auto plant = [&](uint8_t *at, uint32_t marker) {
    void *page = aligned_alloc(0x1000, 0x1000);
    memset(page, 0, 0x1000);
    memcpy(page, &marker, 4);
    const uint64_t v = reinterpret_cast<uint64_t>(page);
    memcpy(at, &v, 8);
    pages.push_back(page);
    return static_cast<uint8_t *>(page);
  };
  uint8_t *first_gs = nullptr;
  for (int i = 0; i < 300; ++i) {
    uint8_t *p = plant(gs.data() + 0x100 + i * 0x40, 1000 + i); // enough for the lists to grow many times
    if (!first_gs) first_gs = p;
  }
  uint8_t *gc_page = plant(gc.data() + 0x1a8, 7);
  plant(gc_page + 0x40, 77);                             // two steps out through REDGameCommon: followed
  plant(first_gs + 0x40, 99);                            // two steps out through the game state: not followed
  plant(eng.data() + 0x20, 8);
  plant(eng.data() + 0x20000, 9);                        // past the engine's first 64 KB: not followed
  memcpy(gc.data() + 0x300, gs.data() + 0x100, 8);       // the same object twice: one page
  // P1 whole (engine +0x8), with a marker past its first page; P2's pointer is null: its region is there, unread
  void *p1 = aligned_alloc(0x1000, 0x11000);
  memset(p1, 0, 0x11000);
  const uint32_t deep = 4242;
  memcpy(static_cast<uint8_t *>(p1) + 0x10000, &deep, 4);
  const uint64_t p1v = reinterpret_cast<uint64_t>(p1);
  memcpy(eng.data() + 0x8, &p1v, 8);
  pages.push_back(p1);
  const std::wstring name = probewriter::write(argv[1], "test", gs.data(), gc.data(), eng.data(), st.data());
  for (void *p : pages) free(p);
  printf("%ls\n", name.c_str());
  return name.empty() ? 1 : 0;
}
