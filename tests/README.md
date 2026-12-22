# Tests

These run on Linux or macOS (a cloud workspace is fine), not in the game. In-game behaviour is confirmed by playing.

## desk/

`tests/desk/run.sh` compiles `situation.cpp` and `eddie.cpp` against stand-in UE4SS headers (`stubs/`, `extra/`) and
runs seven suites, then the event extractor's, the grading evaluator's and the move measurer's. Needs clang++ with C++20. `event_log_stub.h` stands in for the live
event log in the situation suites; `extra/framebar.h` is a copy of the real header and must be kept in step with it.

| Suite | Covers |
| --- | --- |
| test | RLE round trip, capture and tagging, start moved back past a busy move |
| test2 | Round-start lock: buttons held through it, a tag inside it, buffered reversal mid-round |
| test3 | Library: wrong side, decks across matchups, reveal of mixup picks |
| test4 | Takeover key, Eddienput files, drift check cases and stage shift, editing and mixups |
| test5 | Grading in situations: success and mixup_names load, mixup anchors from the CPU's script, the rep waits for the last window, PASS / FAIL notice, nothing saved per rep, a broken condition refuses to load |
| test6 | Neutral situations: tags save both sides with a neutral name; loading as either character; per-side "then" and conditions; the library lists a matchup in both slot orders; the remembered side; mirror matches; schema 3, 2 and 1 folders convert (or refuse) with edits, decks and reps kept |
| test7 | Variants (scripts, CPU setting, conditions, takeover and length per variant; Enter on a situation lists the Original and its variants, Left back; decks naming one), the heartbeat for the app, H stop / F9 play again, Play requests from the app (play.json), a situation made from scratch (`scratch/`, as the app writes it) |
| moveprobe_test | Move measurer's planner against a simulated game: startup, active frames, contact, hitstop left out of the move frames, frame advantage, standing / crouching guard, cancel windows (including one opening after hitstop, and the input buffer), carrying on, the plan file |
| grading_test | Grading evaluator: stance, late and early, hit instead of block, named anchors, overhead/low with `when`, counter hit, hit number, "not" conditions, a rep cut short, parse errors, JSON |
| events_test | Event extractor: blocked standing / crouching, whiff, multi-hit, projectile hit and whiff after the move ended, hit on the attacker's change frame, repeated normal, movement, burst, RC, knockdown, wakeup, counter hit, JSON form |

`load.cpp` is a small loader for checking a real situation folder by hand.

## eddie/

`EDDIENPUT_DIR=<clone of nirgoren/Eddienput> tests/eddie/run.sh [file ...]` plays a script through Eddienput's own
Python (stubbed so it runs headless), the mod's C++ parser and the companion's JavaScript port, and checks all three
give the same per-frame inputs. `writer.cpp` makes random scripts (`./writer <seed>`) for wider checks. Needs clang++,
python3 and node.

## companion/

`node tests/companion/combo_test.js`: the combo console's parser (`tools/companion/static/combo.js`): links,
gatlings, cancels, (hit) / (block) / (whiff), dl, the errors, Tab completion. Also the move file's cancels: drafts, no frame data
(links need dl), the file's input written as the move.

`python3 tests/companion/label_cancel_test.py`: the cancel-labelling CLI (a button during a move with follow-ups is
the follow-up; c.S / f.S asked; windows asked again when wrong; flags; replacing a line; no notation list) and the
notation lists made from Dustloop's data.

`python3 tests/companion/movefile_test.py`: move files (`tools/companion/movefile.py`): Eddienput read the same as the
app's player (needs node), the first draft from a measurement and that a second run keeps edits, the checks (JSON
errors with their line, typos, bad windows), and what the app server sends (measured frame data with the file's
cancels; a broken file reported, not fatal).
