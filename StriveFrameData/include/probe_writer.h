#pragma once
/*
  The memory probe written by the G key (object_dump.cpp): for finding where training mode keeps a setting
  (docs/DEBUGGING.md, "Finding where training mode keeps a setting"; tools/debug/settings_diff.py reads it).

  probe_<stamp>.bin holds the four regions given (the battle game state object, REDGameCommon, the battle engine, the
  round state) and both characters whole ("p1", "p2"), each copied a page at a time so an unreadable page doesn't stop
  the rest, and a page from every object the first three point to. Returns the file's name, or "" if it couldn't be written.
*/
#include <filesystem>
#include <string>

namespace probewriter {
std::wstring write(const std::filesystem::path &dir, const std::string &stamp, const void *game_state, const void *game_common,
                   const void *engine, const void *state);
}
