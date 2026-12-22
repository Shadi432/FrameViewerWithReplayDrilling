# Drift diary

Every step taken to make reps match their recordings: what was seen, what we thought, what was changed, and what
happened. Newest at the bottom. How the logic works now: [REBUILD_AND_DRIFT.md](REBUILD_AND_DRIFT.md); which states
are safe: [STATES.md](STATES.md); how to collect logs: [DEBUGGING.md](DEBUGGING.md).

Each entry: **Seen** (the evidence), **Thought** (the explanation at the time), **Did** (the change), **Result**
(what testing showed, or "not tested yet"). Times are UK time from UE4SS.log.

---

## 19 Dec 2026

### 1. First read of the drift log (evening)

- **Seen:** the DRIFT lines in UE4SS.log fell into four patterns: (a) a throw reported as drift, the position off by
  exactly the stage shift; (b) Johnny recorded in the corner at 1,515,000 but at 1,478,000 on frame 1; (c) the first
  rep clean, later reps drifting around frames 190 to 202 by varying amounts, once with a different hitstun level;
  (d) frame 1 itself differing from rep to rep.
- **Thought:** (a) while thrown, the game holds a position that isn't a place on the stage, so moving it with the stage
  is wrong; (b) the training stage's camera stops short of where the replay's was, and the screen edge pushes the
  cornered character; (c) and (d) unknown, needing more data.
- **Did:** (a) the drift check also accepts the position as the game holds it. (b) The rebuild moves both characters
  by what the camera fell short (up to 300 camera units), and logs "the camera stops at ...". (c, d) Added the per-rep
  trace and drift dumps (`debug/drift_*.csv`: this rep and the previous one, every field the mod reads) and
  `tools/debug/drift_diff.py`.
- **Result:** (a) and (b) not confirmed in game yet: no "camera stops" line has appeared since, so the corner
  situation hasn't been replayed. The dumps worked and drove everything below.

### 2. Crash when saving while stopped (21:37)

- **Seen:** a crash 0.1 s after the mod logged "rebuilt KAO_SP02_HF_Add reached its end, requested CmnActStand". The
  minidump: a null read inside the game's battle update, called from the mod's hook. Just before, a script edit was
  saved while the situation was stopped (H).
- **Thought:** reloading while stopped rebuilt both characters (Johnny mid-move) and then played nothing, so the move
  ran to its end and the end-of-move fallback forced CmnActStand; the game crashed some frames later.
- **Did:** reloading while stopped only reads the files (F9 plays the edit). Added `tools/debug/crash_stack.py` and a
  crash section in DEBUGGING.md.
- **Result:** no crash since. Still open: whether the fallback crashes on its own when a rebuilt move runs out
  while playing.

### 3. Frame-1 freeze after restarting mid-hit (21:30 to 21:35 dumps)

- **Seen:** Ragna vs Johnny "Drifter": Johnny's recorded frame-1 forward dash missed in some reps. In each, the rep
  before had been restarted (F9) in the middle of a hit, both characters frozen in hitstop at that moment; in the next
  rep one or both stayed frozen on frame 1.
- **Thought:** the rebuild never sets the hitstop counter, so what was left of the old hit carried over.
- **Did (21:58):** hitstop is saved with new situations, written at every rebuild (0 without one), and worked out from
  `context.csv` for old ones (a frame with hitstop h is followed by h - 1 frozen frames: checked in an F10
  recording). Added to the drift dump.
- **Result (22:00 to 22:29, about 60 reps of "Drifter - 6H Defence"):** the hitstop pattern is gone. Two reps still
  drifted on frame 1, differently: both characters frozen and the stage middle moved (0 or 1,600 instead of 8,000).
  Probably a stage transition (a wall break) under way when the rep was cut. Open.

### 4. Three new Sol vs Johnny situations (23:04)

You play Johnny (live P1); Sol is the CPU. The training setup has the characters on the opposite sides from the
replays, which the mod handles.

- **Seen and thought:**
  - "Another drifter": Johnny's frame-1 back-dash didn't come out after a rep cut mid-block; training refilled his HP
    and meter on frame 1. Thought: blockstun and hitstun are only written when the start is in stun, so the old
    block ran on.
  - "Drifter": Sol did 2A on frame 1 of every rep after the first. Thought at the time: a press during his knockdown
    held for the wake-up. **Wrong:** it was the dummy's counterattack setting (you, 23:37).
  - "Drifter", first rep after loading or saving: Johnny hit on frame 1 (hitstop 14). Thought: an object (a
    projectile) left over from what was playing before.
  - "3RD DRIFTER" frame 91: Sol blocked Johnny's 5D standing where the recording crouched, every rep. Thought: the
    dummy's Guard setting choosing the block.
- **Did:** nothing in code. Wrote REBUILD_AND_DRIFT.md (sequence diagram, flowcharts, where each check lives) and
  STATES.md (all 156 common states: safe to start in, safe to cut in).
- **Result:** setting the dummy's Guard fixed "3RD DRIFTER" (you). Turning counterattacks off removed the 2A at
  frame 119 of "Another drifter".

### 5. Retest with counterattacks off (23:14 to 23:18)

- **Seen:** frame-1 drifts now only on the first rep after switching situation mid-rep, or after cutting a rep early:
  - Sol did 5A on frame 1 of "Drifter": you switched from "Another drifter" two frames after Sol's script pressed P
    there. The input history is restored, so this press is held somewhere else.
  - Both characters frozen on frame 1 of "3RD DRIFTER": you switched from "Another drifter" about 30 frames after
    Sol's Roman Cancel there. The RC slowdown carried over.
  - Sol pushed exactly 15,750 on frame 1, twice (after a cut rep and after a switch). Cause unknown.
  - "Drifter" frame 45, every rep including the first: everything matches until hitstop ends, then Johnny's block
    slides 7,175 further than recorded. HP and meter differ from the recording: Sol at 420 on frame 1 (recorded 21),
    Johnny refilled by frame 10 (recorded 109), and Johnny's meter not building as recorded.
- **Thought:** the frame-1 cases are all leftovers from what was playing, the same family as the hitstop: waiting
  for everything to settle before a rebuild would handle all of them, including ones we haven't identified. The
  frame-45 slide isn't a leftover (it happens on the first rep); training refills are the visible difference.
- **Did:** updated the docs; added the dummy's Guard (none) and counterattacks (off) to SETUP.md's training settings.
- **Result:** not tested yet.

### 6. HP regeneration off, "Drifter" retested (23:46)

- **Seen:** you turned HP regeneration off and replayed "Drifter": nothing changed (the frame-45 slide included).
- **Thought:** the frame-45 slide isn't the HP refill. Something the rebuild doesn't restore from the recording; the
  only way to see it is to compare memory with the recording.

## 20 Dec 2026

### 7. All four proposals (just after midnight)

- **Did:**
  1. The rebuild always writes the blockstun and hitstun counters as recorded (`applySide`).
  2. A rep waits for both characters to settle before its rebuild: on the ground, able to act, out of stun, hitstop
     and slowdown, no object with a hitbox alive, for 10 frames in a row (longer than the input buffer), at most
     120 frames. Every way a rep starts goes through it (`startRep`); the status line shows WAIT; H cancels the
     wait; a wait that gives up logs what kept them busy. The settled count runs every frame, so a rep started from
     neutral doesn't wait.
  3. First step towards switching training settings: the G key also writes a memory probe (`probe_*.bin`, about
     2 MB: the game state object, REDGameCommon, 1 MB of the battle engine, the round state), and
     `tools/debug/settings_diff.py` finds the values that change with one option and change back.
  4. Drift dumps carry both characters' memory as rebuilt, this rep and the previous one (`drift_*.bin`), and
     `tools/debug/memory_diff.py` compares them, or compares this rep with an F10 recording of the replay at the start
     frame (for the frame-45 slide).
- **Result:** desk tests pass (the wait: starts when settled, gives up after 120 frames, H cancels it; the dump's
  memory blocks; both scripts, one of them on a real F10 recording). Not tested in game yet.

### 8. In game (00:25)

- **Did:** fixed the build (`EXCEPTION_EXECUTE_HANDLER` needs `<excpt.h>`), you rebuilt.
- **Result:** you replayed the three Sol vs Johnny situations ("Drifter", "Another drifter", "3RD DRIFTER"): none of
  them drift any more, the frame-45 slide in "Drifter" included. So waiting to settle plus the stun counters fixed
  every case seen on 19 Dec that wasn't a training setting. Which of the two fixed the frame-45 slide isn't known.

### 9. Training settings probes (18:14 to 18:18)

- **Seen:** 14 probes: Guard None/All/None/after first hit/None/only first hit/None/random/None, counterattack on
  (jump when blocked) and back, HP regeneration normal and back to auto, tension gauge auto (the probe after setting
  it back to normal is missing). No option shows up as a small number that follows the menu. Guard (nine probes, the
  strongest data) leaves only four float values changing in their last bits (menu animation). The other series
  are dominated by repeating records in the game state object (effect or widget pools that change whenever the menu
  is used) and two swapping pairs in the engine.
- **Thought:** the options are in an object these regions point to, not in the regions themselves.
- **Did:** the probe follows every pointer in the game state object, REDGameCommon and the engine's first 64 KB one
  step out and copies a page from each target, named by address so they line up across probes.
- **Result:** not run yet. A shorter Guard series is enough to test it: None, All, None, Random, None.

### 10. G crashed the game (18:34, 18:35)

- **Seen:** both crashes at `main.dll+0x906a8`, a null read in the mod. The build's symbol file put it in the new
  probe writer: a root region read through a reference into the region list, while pointer pages were appended to
  that same list, which moves it.
- **Did:** pointer pages collected in their own list and appended afterwards. The probe writer moved into its own
  file (`probe_writer.cpp`, no game headers) with a test that runs it on fake memory under AddressSanitizer; the test
  reports the old code as heap-use-after-free and passes on the new.
- **Result:** not tested in game yet.

### 11. Wider probe, Guard None/All/None/Random/None (18:42)

- **Seen:** the probe follows pointers now (about 23 MB each). It catches the effects of guarding: the dummy's action
  flags gain bits (flags3 0x800000, flags4 0x2000000, in the character object at engine+0x1A0), and REDGameCommon
  +0x3B8/+0x3BC go 0 to 0x100/11. But every candidate holds the same value for All and for Random, so none of them is
  the option itself. Byte by byte, requiring All and Random to differ, only float bytes moving with the menu remain.
- **Thought:** the option is further out. REDGameCommon is the long-lived game object (save data and the like), the
  most likely owner.
- **Did:** a second step of pointer following from the REDGameCommon pages (up to 12,000 more pages); the probe
  writer test covers it. `settings_diff.py --bytes --distinct` does the stricter comparison.
- **Result:** not run yet.

### 12. Two steps out, Guard None/All/None/Random/None (18:52)

- **Seen:** probes of about 65 MB. Hundreds of candidates, nearly all heap pages that are empty at None and hold
  unrelated data in the setting probes: the same addresses reused for different objects as the menu creates and
  destroys its widgets. Filtering for a small number that's stable at None and different for All and Random left
  one exact-looking hit (REDGameCommon+0x29408 -> +0x47D: 0, 1, 4, matching the menu order None, All, After first
  hit, Only first hit, Random), but the page around it holds different contents in every probe, so it's a
  coincidence.
- **Thought:** memory snapshots can't find the option: what REDGameCommon reaches changes too much with the menu, and
  one step out it isn't there. Finding it would mean reading the game's code (where it decides whether the dummy
  guards). Detecting the effect is easy: with Guard on, the dummy's flags gain bits (flags3 0x800000, flags4
  0x2000000) and REDGameCommon +0x3B8/+0x3BC go nonzero.
- **Result:** open: your call between detecting and warning, or reading the game's code.

### 13. Warn instead of switch (20 Dec)

- **Seen:** your call: detect and warn.
- **Change:** each rep start, after the settle wait and before the rebuild, reads the dummy's flags (the opponent's
  side): both bits set (0x398 & 0x800000, 0x3A0 & 0x2000000; `training_guard`, `training_guard2` in arcsys.h) means
  Guard is on, and the status line starts with DUMMY GUARD ON until a rep starts with it off. Both bits, because one
  alone wasn't seen. Desk test 7 checks it (one bit isn't enough; your side doesn't count). Counterattack isn't
  detected: it would need its own probe (None, On, None) to find a sign in the dummy.
- **Result:** untested in game.

### 14. Counterattacks found (19:05)

- **Seen:** eleven probes: normal, then each counterattack type's first slot set to throw and back (after block,
  after hit, after recovery, after throw break, after position reset). One page changed once per type, at evenly
  spaced offsets, 0 to 7 and back: the page that the battle game state object points to at +0x11D8. At +0x4F0 it
  holds a list of {key, value} pairs ending with key -1; the slots are keys 9*type + 1..3 (1-3, 10-12, 19-21,
  28-30, 37-39), the value the action (0 none, 7 throw). Keys 9, 18, 27, 36 are something else (9 went to 1 while
  after block was set). Guard's probes showed nothing on this page, so Guard isn't in the list.
- **Change:** `training_settings.cpp` reads and writes the 15 slots by key (and does nothing if any key is missing).
  At the first rep of a situation, the slots are saved and set to 0; H, closing, or a rep that can't start puts the
  saved ones back; F9 after H saves and clears again. Leaving the battle mid-situation forgets them rather than
  writing into a battle that may be gone, so they stay off. Desk test 7 checks it.
- **Result:** untested in game. The open question: whether the dummy reads this list during play, or a copy made
  when the menu closes.

### 15. "Immediately crashes the game" (Chaos vs Johnny, 20 Dec)

- **Seen:** two crash reports (19:44, 19:46), both a null read inside the game's own battle update on the first
  frame after loading. The start frame had Johnny in `CmnActKorogari` (the roll after a knockdown) at action time 1,
  with hitstun 9993. `rebuildable` let any state in hitstun start, so the roll got through, though STATES.md says it
  shouldn't.
- **Change:** common states outside the reaction names (roll, wall stick, crumple, dizzy, thrown, float damage)
  need the character able to act, hitstun or not; the hitstun shortcut is kept for characters' own reaction states.
  The crashing recording will still crash when loaded (its start is already saved): delete it and tag again.
- **Result:** untested in game. That the roll is the cause is likely, not proven (Chaos was in hitstun too, but
  plain hitstun starts have run hundreds of reps).

### 16. "Drift candidate" (Chaos vs Johnny, 20 Dec)

- **Seen:** frame 1, every rep: Johnny is 58,956 nearer than recorded (833,000 instead of 891,956), everything else
  equal. The recording has the two 1,211,605 apart; the rebuilt camera is narrower (1,364 wide instead of 1,536), and
  Johnny stops at its edge. Happy Chaos's aim stance zooms the camera out, and the rebuild doesn't know about it.
  Johnny's flags also carry 0x800000 / 0x2000000 in the roll, so DUMMY GUARD ON's bits aren't Guard-only: the check
  runs on a settled dummy, where only Guard has set them so far.
- **Thought:** Chaos has state of his own that the rebuild doesn't write: bullets, focus, the aim stance (and its
  camera), and the curse on the opponent, which also stays across reps. Each needs finding (a G probe with only that
  value changed), then saving at the tag and writing in the rebuild. Starting while Chaos aims would also need the
  camera zoom. Your rule for it: character-specific state lives in its own clearly named place (a file per character,
  say `src/chara/happy_chaos.cpp` with `saveHappyChaos` / `applyHappyChaos`), which the tag and the rebuild call for
  that character only, so nothing character-specific leaks into the general code.
- **Result:** open.

### 17. Chaos probes (20:02)

- **Seen:** twelve probes, three each: bullets (full, one fired, reloaded), curse (Johnny clean, cursed, worn
  off), aim (out, in, out), Steady Aim (out, in, out). Hundreds of candidates each, none clean: the probe only held
  the first 4 KB of each character, and a character object is 66 KB, so his own counters weren't in it. What did
  show: the entity count goes from 4 to 6 with the curse and with aim, 7 with Steady Aim, so those come with objects
  of their own (the rebuild doesn't make or remove other objects).
- **Change:** the probe now holds both characters whole (regions `p1`, `p2`, 68 KB each). The ASan test checks it.
- **Result:** the same twelve probes again with the new build.

### 18. Chaos's values found (20:21)

- **Seen:** the same twelve probes with both characters whole. In Chaos's object, changing with one thing and back:
  - bullets: +0xC994, 6 / 5 / 6 (other candidates also moved in later probes, so aren't it)
  - focus: +0xC970, 10000, 9130 after aiming, 5520 after Steady Aim
  - aim stance: +0xC920, 0 out, 1 aiming, 2 Steady Aim (with many other fields, and new objects)
  - curse: in Johnny's object +0x3A30 (42), +0x3A54 (3), +0xD88C (135); in Chaos's +0xC930 (232); with new objects
- **Change:** characters' own values get their own place, as you asked: `chara_state.h` picks the character's file
  by chara_id, and `src/chara/happy_chaos.cpp` reads and writes bullets and focus. They're saved in situation.json
  ("chara": {...} in that side's start), and written last in the rebuild. Desk tests: `chara_test` (read, write,
  other characters untouched) and the situation.json round trip.
- **Result:** untested in game. Recordings made before this have no Chaos values: tag them again. The aim stance and
  the curse aren't restored (they bring objects the rebuild doesn't create), so a start while Chaos aims, or with
  Johnny cursed, still differs; the curse also still lingers between reps.

### Next

- In game: replay the four situations, including switching between them mid-rep and F9 mid-combo. The frame-1
  drifts should be gone; a WAIT that runs the full 2 s logs why.
- Training settings: set Guard to All, start a situation: the status line should start with DUMMY GUARD ON, and lose
  it at the first rep after setting Guard back to None.
- Counterattacks: set one (say after block to throw), play a situation where the dummy blocks: no throw. H, then open
  the menu: it should show the throw again.
