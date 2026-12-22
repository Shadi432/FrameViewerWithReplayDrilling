#pragma once

#include <string>

/*
  Debug key G (training mode): find the training-mode options by name (build plan Phase 3, 13 Dec 2026).

  The options (HP recovery, tension and burst refill, RISC level, counter hit) are not in the battle memory the
  recorder captures: an F10 capture with menu changes showed nothing that changed once at the menu boundaries. They
  live in an Unreal object, so this walks every live UObject through UE4SS and writes
    <Win64>/StriveFrameViewer_dumps/objects_<time>.txt
  with every object whose class or name contains "Training" and all of its property values (as Unreal exports them
  to text), followed by the class names of objects containing "Setting" (names only, to keep the file readable).
  Dump, change one option in the training menu, dump again: the difference names the field.

  The options turned out not to be readable Unreal properties either (18 Dec 2026), so the same key also writes
    <Win64>/StriveFrameViewer_dumps/probe_<time>.bin
  with large raw memory regions: the battle game state object, the REDGameCommon object, the battle engine (1 MB)
  and the round state, plus a page from every object those point to (one step out; 20 Dec 2026, after the options
  turned out not to be in the regions themselves), and a second step from the REDGameCommon pages. Written by
  probe_writer.cpp. Press G, change ONE training option, press G, change it back, press G: then
    python tools/debug/settings_diff.py probe_1.bin probe_2.bin probe_3.bin
  lists the 4-byte values that changed with the option and changed back (docs/DEBUGGING.md).
*/
namespace objectdump {

// returns a one-line result for the on-screen notice
// game_state: the battle's AREDGameState_Battle (one of the probe's regions)
std::wstring dumpTrainingObjects(void *game_state);

} // namespace objectdump
