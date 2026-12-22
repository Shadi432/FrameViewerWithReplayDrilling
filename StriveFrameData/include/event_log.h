#pragma once

#include "events.h"

class asw_engine;

#include <string>
#include <vector>

/*
  Event log: runs the event extractor (events.h) on the live game and writes what it finds.

  Every simulated frame in training mode and offline replays, the game is read into an events::EvFrame and fed to one
  extractor. Its events go to up to three places:
    - Situation reps: from the rebuild to the end of the rep, kept in memory and handed to grading when the rep ends
      (not saved). "f" counts frames from the rebuild (the lead-in starts at 1).
    - F10 recordings: events_<time>.jsonl next to dump_<time>.csv. Sides are "p1" / "p2"; "f" is the CSV row.
    - The on-screen event feed (N toggles, training and replays): the last few events, newest at the bottom.
  "gf" is always the engine's GameFrame. Events about a move's end (active_end, whiff) are written when the move ends,
  after events of later frames: sort by "f" when reading.

  The extractor is reset when the game frame goes backwards (replay seek or rewind, new match), when the round
  changes, and when a rep starts (the rebuild moves both characters at once).
*/
namespace event_log {

// after every simulated frame (training or offline replay), after the frame bar and the recorder have sampled
void afterFrame();
// drop everything in flight (mode change, match start)
void reset();

// situation reps (situation.cpp): beginRep right after a rebuild; endRep when the rep ends. `out`, if given, gets the
// rep's events (engine sides, "f" in rep frames, sorted by frame) for grading. Nothing is written; returns "".
void beginRep(int you_side, const std::string &situation_id);
std::string endRep(std::vector<events::Event> *out = nullptr);
void discardRep();

// one frame of the live game as the extractor reads it (also used by the move measurer, moveprobe.h)
events::EvFrame readFrame(asw_engine *engine);

// N: on-screen event feed on/off; returns the notice
std::wstring toggleFeed();
bool feedOn();
std::vector<std::wstring> feedLines();

} // namespace event_log
