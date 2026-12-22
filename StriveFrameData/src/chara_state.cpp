// See chara_state.h. No game headers: the desk tests run it on fake memory.
#include "chara_state.h"

#include "chara/happy_chaos.h"

charastate::Values charastate::read(int chara, const void *player) {
  if (!player) return {};
  if (chara == happychaos::CHARA_ID) return happychaos::read(player);
  return {};
}

void charastate::apply(int chara, void *player, const Values &values) {
  if (!player || values.empty()) return;
  if (chara == happychaos::CHARA_ID) happychaos::apply(player, values);
}
