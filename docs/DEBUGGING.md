# Debugging the Situation Library

Most problems can be diagnosed from files the mod and the app already write. A user with a problem sends those files;
a developer reads them with the steps below.

How the rebuild and the drift check work, with diagrams and where each check lives: [REBUILD_AND_DRIFT.md](REBUILD_AND_DRIFT.md).

## What to send

When something is wrong with a situation (it plays differently from the recording, a move comes out wrong, the
grade is off):

1. **`UE4SS.log`**, in the game's `RED\Binaries\Win64` folder. Every rebuild, drift and save is logged there. It
   starts fresh each time the game starts, so send it before restarting the game.
2. **The situation**: the app's **Export zip** button on the situation (its scripts, `situation.json` and
   `context.csv`, the recording frame by frame).
3. **Drift dumps**, if the status line showed DRIFT: `StriveFrameViewer_library\debug\drift_*.csv` and the `.bin`
   with the same name beside each (at most 3 per loading of a situation; the log line `[situation] drift details:`
   names each one).
4. What you did: which variant, whether you took over or let both characters play, and which training stage.

For app problems, also the companion's console window text (the browser's developer console if a page misbehaves).

**If the game crashed**, also send the newest folder in `%LOCALAPPDATA%\GGST\Saved\Crashes\`
(`UE4CC-Windows-<id>_0000`: `UE4Minidump.dmp` and `CrashContext.runtime-xml`), and the `UE4SS.log` from that run,
before starting the game again (it's replaced each start). Say what you did just before it.

## Log lines

| Line | Means |
| --- | --- |
| `[situation] saved <folder> (N frames before the tag, M after)` | A tag was saved as a situation |
| `[actionset] rebuilt <name>: spec0 <state>@<time> on P1, spec1 <state>@<time>; stage shift S; playing N frames, live from frame L` | A rep started. Stage shift: camera units between the recorded stage's middle and this one's (stages sit at different places in the world). "live from": the takeover frame; missing when nobody takes over |
| `[actionset] <name>: the camera stops at X here (recorded Y): both characters moved Z` | This stage's camera couldn't go where the recording had it; both characters were moved by the difference to keep their place against the screen edge (see drift causes) |
| `[situation] <name>: DRIFT frame F: you/opponent <state>@<time> x<pos> (recorded <state>@<time> x<pos>)` | The first frame where the rep didn't match the recording while it should have (both sides playing recorded inputs, or after the takeover with you still on script). Positions are relative to the stage middle |
| `[situation] drift details: <file>` | A drift dump was written (the `.csv` named, and a `.bin` beside it) |
| `[situation] <name>: started without waiting any longer (120 frames): <reason>` | A rep waited 2 s for both characters to settle and started anyway; the reason says what kept them busy ("P2 in hitstun, blockstun or a knockdown", "an object with a hitbox is alive", ...) |
| `[actionset] recorded input playback finished` | The scripts ran out; the rep ends after a short grace period |
| `[rewind] ...` | Replay rewinding (keyframes, wall breaks); not part of situations |

The same DRIFT text shows on the in-game status line for the rest of the rep.

## Reading a drift dump

```
python tools/debug/drift_diff.py "<library>\debug\drift_<time>_<situation>.csv"
```

It prints the first frame where this rep differs from the recording, and the first frame and fields where this rep
differs from the previous rep. The dump itself is a CSV with:

- `rep`: `this` (the rep that drifted, up to the drift frame) or `previous` (the whole rep before it, same situation).
- per side (`you_`, `opp_`): state, action time, position (`pos_x` relative to the stage middle like `context.csv`;
  `pos_x_raw` as the game holds it), velocity, pushback, facing, HP, tension, burst, RISC, can act, hitstun and
  blockstun (flag and counter), hitstop (frames left frozen), the five action-state flag words, the allowed-action masks, the input fed that frame,
  a hash of the input buffers, and on `this` rows the recorded state, action time and position.
- the camera's centre and edges.

How to read it:
- **Same inputs, different frames between `previous` and `this`**: something survives from one rep to the next that
  the rebuild doesn't reset. The first field that differs names it (or rules things out: if every listed field
  matches until the state changes, the cause is something the mod doesn't read yet).
- **A character's action time doesn't move between rows**: hitstop (or a super freeze). At the end of `previous`
  followed by a frame-1 drift in `this`, it's something carried over from the cut-off rep.
- **`this` differs from the recording on frame 1**: the rebuild itself is off. Compare the first `this` row with
  `situation.json`'s `start`.
- **An input column differs on an early frame**: input timing at the start of playback.

### Memory as rebuilt

The `.bin` beside each dump holds both characters' memory just after the rebuild, for this rep and the previous one.

```
python tools/debug/memory_diff.py "<library>\debug\drift_<time>_<situation>.bin"
```

lists every 4-byte value that differs between the two reps' memory as rebuilt. The rebuild writes the same values
every rep, so anything listed was left over from before it: a field the rebuild doesn't put back. Known fields are
named; pointers are left out (`--pointers` shows them).

To find what the rebuild doesn't restore from the recording (a drift on every rep, even the first), record the replay
over the same moment with F10, then:

```
python tools/debug/memory_diff.py "<...>.bin" --recording "<dumps>\raw_<time>.bin" --frame <game frame>
```

where the game frame is the `game_frame` of offset 0 in the situation's `context.csv`. Each character is matched to
the recording's side by character ID.

## Reading a crash

```
pip install minidump
python tools/debug/crash_stack.py "<crash folder>\UE4Minidump.dmp"
```

For a crash in the mod (`main.dll+...`), the build's symbol file names the function and line:
`llvm-symbolizer --obj=build/StriveFrameData/Game__Shipping__Win64/StriveFrameData.dll --relative-address 0x<offset>`
(with `StriveFrameData.pdb` beside it, from the same build as the `main.dll` that crashed).

The crash report's own call stack is usually just ntdll repeated. `crash_stack.py` prints the faulting address as
module+offset and every pointer on the crashing thread's stack into the game, UE4SS or the mod (`main.dll`). Read top
down: the game's frames first, then the first `main.dll` entry is the mod code that called into the game (with the
UpdateBattle hook, the call to the original function). Then the last lines of `UE4SS.log` say what the mod did just
before (its lines have times to the microsecond; the crash folder's file times say when it crashed).

## Crashes found so far

| When | What the logs showed | Status |
| --- | --- | --- |
| 19 Dec 2026, saving a script edit while the situation was stopped (H) | Null read inside the game's battle update (`GGST-Win64-Shipping.exe+0xc55f81`), called from the mod's UpdateBattle hook. Just before: the save reloaded the stopped situation, which rebuilt both characters at the start (Johnny mid-move, `KAO_SP02_HF_Add`) and left them with no script playing; the move ran to its end and the mod's end-of-move fallback asked for `CmnActStand` ("reached its end, requested CmnActStand"); about 8 frames later the game crashed | Reloading while stopped no longer rebuilds (the edits load, F9 plays them). Still to check: whether asking for `CmnActStand` at the end of that move crashes on its own (play a variant where Johnny's script does nothing for the first second) |
| 20 Dec 2026, loading "Immediately crashes the game" (Chaos vs Johnny) | The same address (`+0xc55f81`, null read in the battle update, from the UpdateBattle hook), on the first frames: the start had Johnny in the roll after a knockdown (`CmnActKorogari`, action time 1), let through by its hitstun | The roll (and wall stick, crumple, dizzy, thrown) can't be a start unless able to act (DRIFT_DIARY 15). Two crashes at one address after rebuilds into unusual states: that address may be the game finding a state without what it expects |

| 20 Dec 2026, pressing G (the memory probe) | Null read in the mod itself (`main.dll+0x906a8`), which the build's `.pdb` resolves with `llvm-symbolizer --obj=StriveFrameData.dll --relative-address 0x906a8` to `writeProbe`, object_dump.cpp line 122: reading a root region through a reference into the region list while appending pointer pages to that list; the list moved | Fixed: pointer pages go in their own list. The probe writer moved to `probe_writer.cpp` and is tested under AddressSanitizer, which reports the old code as heap-use-after-free |

## Drift causes found so far

| Seen as | Cause | Status |
| --- | --- | --- |
| DRIFT during a throw (`CmnActLockWait`), the position off by exactly the stage shift × 1000 | While thrown, the game holds a position that isn't a place on the stage; the drift check moved it with the stage | Fixed 19 Dec 2026: such positions are compared as the game holds them |
| DRIFT on frame 1, a cornered character pushed out of the corner by a fixed amount (37,000 seen) | The training stage's camera stops short of where the replay's was (stages aren't all the same width), and the screen edge pushes the cornered character in | Fixed 19 Dec 2026, to be confirmed in game: the rebuild moves both characters by what the camera fell short (log line above) |
| Frame 1 varies between reps: a character stays frozen in the move it was rebuilt into, so a buffered move (a dash) misses its frame | Hitstop carried over: the rep before was restarted (F9) in the middle of a hit, and the rebuild didn't reset the hitstop counter, so the new rep's characters stayed frozen for what was left of it. Seen in drift dumps on 19 Dec 2026: the previous rep's last rows froze (same action time) on a hit, and the next rep's first row still had the rebuilt action time | Fixed 19 Dec 2026, to be confirmed in game: the rebuild always sets hitstop, from the situation (saved from now on) or, for situations saved before, worked out from `context.csv` (a frame with hitstop h is followed by h - 1 frozen frames) |
| The first rep after loading is clean, later reps drift late in the situation by a varying amount (once a different hitstun level) | State carried from the previous rep that the rebuild doesn't reset. Hitstop was one (above); others possible: combo scaling, RISC, leftover projectiles or other objects | Open: check again with the hitstop fix; the drift dump compares the two reps |
| Frame 1 after a save reloaded the situation: the opponent acted out of the move it was rebuilt into (crouched on its first scripted input) | Not known. Seen once, on the first rep after a reload, before reloading while stopped stopped rebuilding | Open: send a dump if it happens again |
| The CPU does a move the script doesn't (2A), or blocks standing where the recording crouched | Training settings: the dummy's counterattack, and its Guard setting, act on their own on top of the script | Counterattacks are turned off while a situation plays (training_settings.h). Guard can't be: the status line shows DUMMY GUARD ON while it's on |
| Frame 1 of the first rep after switching situation, or after cutting a rep early: a move from nowhere (5A), both characters frozen, or a character pushed by a fixed amount (15,750) | Left over from what was playing: a press still in the game's buffer, Roman Cancel slowdown, something unknown | Fixed 20 Dec (confirmed in game on the three situations it was seen in): a rep waits for both characters to settle before its rebuild (REBUILD_AND_DRIFT.md, 2a); the stun counters are always written |
| A block at the same frame slides further than recorded on every rep (Drifter, frame 45, 7,175) | Not known exactly. HP regeneration off didn't change it | Gone since 20 Dec (waiting to settle and the stun counters); if it comes back, compare the memory as rebuilt against an F10 recording of the replay (Memory as rebuilt, above) |

## Finding where training mode keeps a setting

The mod reads and writes the dummy's counterattack settings (training_settings.h: game state +0x11D8, then a key/value
list at +0x4F0). Guard wasn't found even two steps out (DRIFT_DIARY 12), so for Guard it detects the effect instead
(the dummy's flags, DUMMY GUARD ON in the status line). To look for another setting:

1. In training mode, press **G**. Besides the object dump it writes `StriveFrameViewer_dumps\probe_<time>.bin`:
   the battle's game state object, the REDGameCommon object, 1 MB of the battle engine, the round state and both
   characters whole (`p1`, `p2`), plus a
   page from every object those point to (one step out), and from everything those REDGameCommon pages point to
   (two steps out). Up to about 85 MB, and it can take a few seconds.
2. Change **one** option in the training menu (Guard: none to all). Close the menu. Press **G**.
3. Change it back. Close the menu. Press **G**.
4. Optionally once more: another value of the same option, G, back, G.
5. `python tools/debug/settings_diff.py probe_1.bin probe_2.bin probe_3.bin [probe_4.bin probe_5.bin]`

Several options in one series (normal, option 1, normal, option 2, normal...) is faster, and a structure holding all
of them shows up as one page with a change for each option at evenly spaced offsets: that's how the counterattack
list was found (DRIFT_DIARY 14).

It lists the values that changed with the option and changed back. If it lists nothing, the option lives outside
these regions. With two different settings of the same option (None, All, None, Random, None), add `--distinct`:
the option itself holds a different value for each setting, while effects of the option (the dummy's guard flags)
hold the same one. `--bytes` compares single bytes. Float values (a top byte of `0x3F`, `0xBF`, `0x40`, `0xC0`)
moving with the menu are animation, not options.

## Work the mod does in the background

Worth checking first if the game ever stutters with the mod loaded. In training mode, every frame:

| What | How often | Cost |
| --- | --- | --- |
| Checks the loaded situation's files for changes (`situation::pollPlayRequest`): the modified time of `situation.json` and each script file it uses | Every 30 ticks (about twice a second), while a situation is loaded | A few file-time reads |
| Checks `play.json` for a Play request from the app (same function) | Every 30 ticks | One file-time read; the file is read only when it changed |
| Writes `game_status.json` (what's loaded, for the app) | Every 120 ticks (about every 2 s), and after a reload | One small file write |
| Reloads the situation when one of its files changed: reads and parses the files, rebuilds, and the rep starts again. While stopped (H) it only reads them: F9 plays the edited version | Only when a file changed (the app saves about 0.7 s after you stop changing something) | About one frame of work. An edit that doesn't load is reported once, not retried |
| Drift check and the per-rep trace (`checkDrift`, `traceFrame`) | Every frame of a rep while the recording should match | Small; the trace keeps at most the situation's length + 60 frames per rep |
| Settled test (`actionset::settledNow`): both characters' state, and every object for a hitbox | Every frame in training | A loop over the game's objects (at most about 100) |
| Memory snapshot of both characters | Each rebuild | Two copies of 66 KB |
| Frame bar, F10 recording, move probe, event log | Every frame (the F10 recording only while recording) | The frame viewer's own work |

The file checks are synchronous calls on the game thread. On a slow or networked drive (or one a cloud-sync tool is
holding), they're the first suspect for a regular hitch about twice a second: try with the library on a local drive.

## Developer checks

- Desk tests: `bash tests/desk/run.sh` (test4 covers the drift check: throws, camera shift, the dump and its memory;
  test7 reloading and waiting to settle).
- Debug scripts: `python3 tests/debug/memory_diff_test.py`, `python3 tests/debug/settings_diff_test.py`,
  `bash tests/debug/probe_writer_test.sh` (the probe writer under AddressSanitizer).
- Companion: `node tests/companion/combo_test.js`, `python3 tests/companion/movefile_test.py`,
  `python3 tests/companion/label_cancel_test.py`.
- The frame-by-frame recorder (`StriveFrameViewer_dumps`) and K rebuild are the lower-level tools for rebuild work
  (see `docs/SETUP.md`).
