#pragma once
/*
  The training dummy's counterattack settings, read and written in place so a situation can turn them off while it
  plays and put them back on H (situation.cpp, startRep / stopOrClose / close).

  Found with the G probe (20 Dec 2026, docs/DRIFT_DIARY.md 14): the battle game state object holds, at +0x11D8, a
  pointer to an object whose +0x4F0 is a list of {int key, int value} pairs ending with key -1. The counterattack
  types, in the menu's order (after block, after hit, after recovery, after throw break, after position reset), are
  keys 9*type + 1..3, one per action slot; the value is the slot's action (0 none, 7 throw). The Guard setting isn't
  in that list.
*/
#include <array>
#include <optional>

namespace trainingsettings {
constexpr int COUNTER_TYPES = 5, COUNTER_SLOTS = 3;
using Counters = std::array<int, COUNTER_TYPES * COUNTER_SLOTS>; // type-major: [type * COUNTER_SLOTS + slot]

// nullopt if the object or any of the 15 keys isn't where it should be (nothing is written then)
std::optional<Counters> readCounters(const void *game_state);
bool writeCounters(void *game_state, const Counters &values);
} // namespace trainingsettings
