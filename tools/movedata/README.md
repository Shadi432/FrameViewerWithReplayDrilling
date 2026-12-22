# Move data (developer)

The companion app's combo console and timeline use two kinds of move data:

- **Cancels and inputs, tested by hand**: one move file per character, `tools/companion/data/moves/<Character>.json`,
  edited directly and kept in git. What a move cancels into, the frame window, and whether that holds on hit, on
  block or on whiff are the game's truth only once someone has tried it; the file's layout is explained at the top of
  `tools/companion/movefile.py`. Where a character has a move file, its cancels replace the measured ones.
- **Frame data** (startup, active, recovery, when each side can act): measured by the mod
  (`StriveFrameData/include/moveprobe.h`) until the frame viewer exports its own numbers.

## Labelling a character by hand

1. Measure the character (below), then `python tools/movedata/seed_moves.py Johnny` starts the move file: every
   measured cancel as a draft line (`"draft": true`), supers and throws with a `"test"` note. Running it again only
   adds moves that aren't in the file yet; what you've edited is never touched.
   To label a character before measuring anything, `seed_moves.py Elphelt --blank` starts the file from the move
   list instead: every move's input and no cancels.
   Cancels can be added without editing JSON: `python tools/movedata/label_cancel.py --character Elphelt --move
   214S` asks what you press to cancel it (a button during a move with follow-ups is the follow-up: S during 214S is
   214S~S) and the frames on hit, block and whiff, then writes the line. Move names come from the character's notation
   list, `tools/companion/data/notation/<Character>.json`, made once per game from Dustloop's data with
   `make_notation.py` (run it again only when that data is pulled again).
2. In training mode, try each line in game (frame bar on), fix the window or the contexts, and delete `"draft"` once
   it's right. Add the follow-ups the measurer didn't try, and remove the ones that don't exist. A move's `"input"` is
   what the combo console writes for it (Eddienput: `[6] D ]6[` is forward throw).
3. `python tools/movedata/check_moves.py Johnny` (or `--all`) finds mistakes (JSON errors with their line, typos in
   field names, inputs that aren't Eddienput, bad windows, follow-ups the character doesn't have) and lists what sticks
   out: drafts left, moves still to test, windows that differ from the latest measurement, moves not in the file yet.
4. The app reads the file each time a situation opens: reopen it to see an edit. A file that can't be read is
   named in the combo console's note, and the app carries on with the measured data. Commit the file.

## Frame data (each character, re-run after every patch)

The frame data comes from the frame viewer's own calculation (the numbers on its text line under the frame bar):
the mod plays each move once on hit, on block and on whiff and saves what the frame viewer shows for it.

1. `python tools/movedata/make_plan.py Johnny` (or `--all` for every character) writes the plan into the library
   (`movedata/plan_Johnny.json`): every ground normal and special. Air moves and held or charged inputs aren't
   played yet. Supers and throws aren't played at all (long, with effects of their own): they're listed for checking
   by hand, and so is any move that turns out to come out as a throw. Moves the game no longer has (Wild Assault)
   are left out.
2. Training settings for the dummy (P2): **Guard: none** (the mod makes it block through its inputs; a dummy that
   guards by itself spoils the hit tests, and it stops and says so), counter hits off, throw tech off, burst off,
   stance standing. Then, with the character on P1, both standing still, press **M**. The status bar shows progress;
   **M** stops, and **M** again carries on where it left off (results are saved after every move; moves measured
   before the frame viewer's numbers were saved are measured again). Each move takes a few seconds per context. When
   a character is done the mod waits: pick the next character that still needs measuring on P1 (the status bar lists
   them) and it starts by itself once both stand still. Picking characters is yours: the mod's inputs reach the
   fight, not the menus.
3. `python tools/movedata/report.py Johnny` prints the frame viewer's numbers next to Dustloop with every difference
   marked `<<`, what changed since the shipped data (after a patch), moves where the measurer's own count disagrees
   with the frame viewer, and what to check by hand. Look at the marked ones in game.
4. `python tools/movedata/report.py Johnny --ship` copies the file into the app's data
   (`tools/companion/data/movedata/`). Commit it, with the game build it was measured on (in the file).

Until a character is shipped, the app uses the library's latest measurement.

### Measured cancels (optional)

`make_plan.py Johnny --cancels` also tries follow-ups out of every move (every ground normal, the fastest special and
super standing in for special and super cancels, jump, dash, a special's own follow-ups), every 4 frames from
contact, then narrows each window to the frame: hours per character. It only gives a first draft for a move file
(seed_moves.py); the move file, tested by hand, is what the app uses.
