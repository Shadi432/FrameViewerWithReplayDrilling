#pragma once
#include <utility>
#include <vector>

#include "common.h"

class FrameBar {
  PIMPL

public:
  ~FrameBar();
  FrameBar();
  void addFrame();
  void reset();
  void draw();
};
// The frame bar's own per-frame "active" test, shared with the event extractor (event_log.cpp): whether each side's
// hitbox (or throw) is active, and whether a projectile it owns is active, from the current move or an earlier one.
// Filled once per simulated frame while a round is active; game_frame says which frame it describes.
namespace framebar {
struct ActiveSample {
  int game_frame = -1;
  bool hitbox[2] = {};
  bool projectile[2] = {};
  bool old_projectile[2] = {};
};
const ActiveSample &lastActive();

// The frame viewer's numbers for a side, as its text line shows them now (side 0 = P1): startup, then each active
// stretch with the gap after it (the last gap is the recovery), and frame advantage (+ = that side). valid: a move
// with active frames has been seen. Advantage is only meaningful after a hit or a block.
struct Stats {
  bool valid = false;
  int startup = 0;
  std::vector<std::pair<int, int>> actives; // {active frames, frames after}; the last "after" is the recovery
  int advantage = 0;
};
Stats currentStats(int side);
} // namespace framebar
