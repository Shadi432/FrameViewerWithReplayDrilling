#pragma once
/*
  Values only some characters have, which a situation saves at the tag and the rebuild writes back (Happy Chaos's
  bullets, say). There's no general way to find these: each character's are found by hand (docs/DEBUGGING.md, the G
  probe) and live in that character's own file under src/chara/, named after the character. This file only picks the
  character's file by chara_id; characters without one have no values.
*/
#include <map>
#include <string>

namespace charastate {
using Values = std::map<std::string, int>; // name -> value, as saved in situation.json ("chara": {...})

Values read(int chara, const void *player);                 // player: the character's object (asw_player)
void apply(int chara, void *player, const Values &values); // only the names the character's file knows
} // namespace charastate
