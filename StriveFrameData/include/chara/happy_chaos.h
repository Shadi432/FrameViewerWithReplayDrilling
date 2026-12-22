#pragma once
/*
  Happy Chaos's own values (chara_state.h): what the rebuild must write for him besides what every character has.

  Found with the G probe (20 Dec 2026, docs/DRIFT_DIARY.md 18), in his character object:
    bullets  +0xC994  6 full; 5 after one shot, 6 again after reloading
    focus    +0xC970  10000 full; 9130 after a moment of aiming, 5520 after Steady Aim
  Not handled yet: the aim stance itself (+0xC920: 0 out, 1 aiming, 2 Steady Aim) and the curse on the opponent;
  both come with objects of their own that the rebuild doesn't create.
*/
#include "chara_state.h"

namespace happychaos {
constexpr int CHARA_ID = 17;

charastate::Values read(const void *player);
void apply(void *player, const charastate::Values &values);
} // namespace happychaos
