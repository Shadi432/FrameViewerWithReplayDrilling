# Rebuild and drift: how a rep is made to match the recording

For reviewing the logic that keeps a situation's reps identical to what was recorded. It describes the code as of
20 Dec 2026 (just after midnight), with proposals 1, 2 and 4 built and 3's first step (the probe) built; section 5
says what's in game-tested state. Line numbers are a guide: search for the function
names if they've moved. How to collect and read logs is in [DEBUGGING.md](DEBUGGING.md).
Which character states are safe to start a rep in, or to cut one in: [STATES.md](STATES.md).

**The idea in one paragraph.** A situation is a recorded moment. A rep doesn't replay the match from its start: it
writes both characters' state at one start frame straight into the game (the *rebuild*), then feeds both characters'
recorded inputs frame by frame. If everything the game uses was put back, the game produces the same frames as the
recording. A *drift* is the first frame where it doesn't. Every anti-drift measure below is one of three kinds:
**put back something the game uses** (at save or at rebuild), **avoid moments that can't be put back** (when picking
the start frame), or **let the game finish what it's doing before a rebuild** (so nothing from what was playing before
carries over).

## Where things are

| File | What it does for this |
| --- | --- |
| `StriveFrameData/src/dllmain.cpp` | The game hooks: the per-tick hook (`hook_UpdateBattle`, 536), the per-frame hook (`hook_UpdateBattleSub`, 686), the input hook (`hook_UpdateBattleInput`, 721). Order of everything per tick |
| `StriveFrameData/src/situation.cpp` | Saving a tag (`finishTag`, 1595), loading (`loadFile`, 740), starting a rep and waiting to settle (`startRep`, 1285; `SETTLE_MAX`, 49), the drift check (`checkDrift`, 1449), the per-rep trace and dump (`traceFrame` 1351, `writeDriftDump` 1368), auto-reset and the end of a wait (`afterFrame` 1495, `beforeTick` 1535), reloading edits (`pollPlayRequest` 1947, `reloadFiles` 2098, `reset` 2122) |
| `StriveFrameData/src/chara_state.cpp`, `src/chara/*.cpp` | Values only some characters have (Happy Chaos's bullets and focus): read with the start, written last in the rebuild; one file per character (DRIFT_DIARY 18) |
| `StriveFrameData/src/action_set.cpp` | The rebuild itself (`actionset::rebuild`, 628; `applySide` 460; `applyCamera` 509), the settled test (`settledNow`, 94), feeding recorded inputs (`onInput`, 823), reading a character (`readSide`, 715), which frames can be a start (`rebuildable`, 287), settled counting and the end-of-move fallback (`afterFrame`, 772) |
| `StriveFrameData/include/action_set.h` | `SideState`: every per-character value saved and restored; `SETTLE_FRAMES`, `settled()`, `rebuildSnapshot()` |
| `StriveFrameData/src/object_dump.cpp` | The G key: training objects, and the memory probe for finding training settings |
| `tools/debug/` | `drift_diff.py` (drift dumps), `memory_diff.py` (memory as rebuilt, between reps or against an F10 recording), `settings_diff.py` (memory probes), `crash_stack.py` (crash minidumps) |
| `tests/desk/test4.cpp`, `test7.cpp`, `tests/debug/` | Desk tests for the drift check, hitstop, the dump and its memory, reloading, waiting to settle; the debug scripts |

## 1. Saving a tag: picking a start frame

The mod keeps the last few seconds of frames in memory (`capture`, every frame). When you tag, `finishTag` picks the
start frame by walking back from the tagged frame until both characters can be rebuilt; if nothing before the tag
works, it tries up to 1 s after it (keeping at least half a second to play), and the takeover moves with it.

```mermaid
flowchart TD
    T["Tag pressed at frame F<br/>finishTag (situation.cpp 1538)"] --> S["start = F"]
    S --> R{"Both characters rebuildable?<br/>actionset::rebuildable (action_set.cpp 245)<br/>on the ground; in neutral or a reaction<br/>(knockdown, guard, hitstun by name...);<br/>other common states only if able to act<br/>(not the roll, wall stick, crumple, dizzy, thrown);<br/>not mid-jump, landing or dash"}
    R -- no --> B
    R -- yes --> P{"A button newly pressed in the<br/>6 frames up to start?<br/>recentPresses, PRESS_WINDOW (situation.cpp 52)"}
    P -- no --> OK["Start frame found"]
    P -- yes --> L{"In the round-start lock?"}
    L -- yes --> RP["Keep start; clear the press from the saved<br/>input history and press it again on frame 1<br/>(situation.cpp 1624)"] --> OK
    L -- no --> B{"Can move back?<br/>within MAX_MOVE_BACK (5 s),<br/>frames contiguous, same round"}
    B -- yes --> D["start = start - 1"] --> R
    B -- no --> FW{"A usable frame up to 60 after F<br/>(30 left to play)?<br/>START_FORWARD, MIN_LENGTH"}
    FW -- yes --> OK
    FW -- no --> X["Not saved: no usable frame<br/>(the message counts airborne, mid-action, fresh press)"]
    OK --> W["Write situation.json (start: both SideStates,<br/>input history, camera, stage middle),<br/>scripts (recorded inputs, facing-relative),<br/>context.csv (state, time, position per frame)"]
```

Why each check exists:

| Check | Avoids | Found |
| --- | --- | --- |
| Not in the air | Air states (jump, air dash, air hitstun, launch) don't restore reliably by setting them | Dec 2026 |
| Not partway through own action (unless a reaction) | A move set halfway doesn't carry its momentum, cancels or spawned objects | Dec 2026 |
| No press in the last 6 frames | A press still waiting in the game's buffer can't be put back; it came out late | 13 Dec |
| Round-start lock exception | At round start everyone holds buttons; re-pressing on frame 1 keeps those tags possible | 13 Dec |

## 2. One rep, tick by tick

```mermaid
sequenceDiagram
    autonumber
    participant G as Game
    participant D as dllmain.cpp hooks
    participant S as situation.cpp
    participant A as action_set.cpp

    Note over G,A: Every tick (hook_UpdateBattle, dllmain.cpp 536)
    G->>D: UpdateBattle
    D->>S: beforeTick() (618): a rep due?
    S->>S: startRep() (1285): characters match? both settled?
    alt not settled
        S->>A: stopPlayback: nothing fed while waiting (WAIT on the status line)
    else settled (or the wait gave up)
        S->>S: pick mixup options, build inputs
        S->>A: rebuild(spec) (action_set.cpp 628)
        A->>G: write both characters (applySide 460), camera (applyCamera 509),<br/>camera shortfall shift (652), input history (670)
        A->>A: playback starts at this GameFrame (685), memory snapshot (692), watch both characters (699)
    end
    D->>S: reset() on F9 (629), a load, or pollPlayRequest() (635): same startRep path
    D->>G: orig_UpdateBattle: runs 0, 1 or 2 frames

    loop each simulated frame
        G->>D: UpdateBattleInput per input analyzer (721)
        D->>A: onInput (766): recorded input for frame GameFrame - start,<br/>or the pad / dummy from the takeover frame on
        G->>G: simulate the frame
        G->>D: UpdateBattleSub (686)
        D->>A: afterFrame (772): count settled frames (settledNow 94),<br/>a rebuilt move reached its end? request CmnActStand
        D->>S: afterFrame (1495): capture
        alt waiting to settle
            S->>S: settled for 10 frames, or 120 frames waited? reset_due
        else playing
            S->>S: traceFrame (1351), checkDrift (1449): drift? write the dump once (1368), show DRIFT
            S->>S: span + 30 frames passed? reset_due
        end
    end

    Note over D,S: Every 30 ticks: pollPlayRequest (1947)
    D->>S: situation files changed?
    alt playing
        S->>S: reset(): reload files and startRep (rep restarts)
    else stopped (H)
        S->>S: reloadFiles only (2098): F9 plays the edit
    end
```

## 2a. Waiting to settle before a rebuild

Every way a rep starts (auto-reset, F9, loading one, a reload while playing) goes through `startRep`, which waits
for both characters to settle before rebuilding. `actionset::afterFrame` counts settled frames every frame, whether a
situation is playing or not, so a rep started from neutral doesn't wait at all.

```mermaid
flowchart TD
    D["A rep is due: startRep (situation.cpp 1285)"] --> Q{"actionset::settled()?<br/>10 settled frames in a row"}
    Q -- yes --> RB["Rebuild now"]
    Q -- no --> W["Stop feeding inputs, status WAIT<br/>(you have the pad; the dummy does what training mode says)"]
    W --> F["Each frame: situation::afterFrame (1495)"]
    F --> Q2{"Settled now, or 120 frames waited (SETTLE_MAX)?"}
    Q2 -- no --> F
    Q2 -- "waited too long" --> LOG["Log what kept them busy<br/>(actionset::unsettledReason)"] --> RB2
    Q2 -- settled --> RB2["reset_due: beforeTick rebuilds (startRep without waiting)"]
    H["H while waiting"] --> STOP["Stopped, no longer waiting"]
```

A frame is settled (`settledNow`, action_set.cpp 94) when, for both characters: hitstop is 0, on the ground, not in
hitstun, blockstun, a knockdown, a roll, stagger or guard crush, able to act, and not slowed down (Roman Cancel); and no
other object with a hitbox is alive. Ten in a row (`SETTLE_FRAMES`) is longer than the game's input buffer, so a press
still in it comes out (and makes the character busy) before the wait ends. The move measurer has its own, stricter
wait (both standing for 25 frames, `moveprobe.cpp`); merging the two is a candidate for later.

## 3. What the rebuild puts back

`actionset::rebuild` (action_set.cpp 628), per character via `applySide` (460), then for both. It only runs once both
characters have settled (section 2a).

```mermaid
flowchart TD
    A["rebuild(spec)"] --> SH["Stage shift: recorded stage middle -> this stage's<br/>(stages sit at different world offsets)"]
    SH --> AS["applySide, both characters"]
    AS --> A1["state + action time (setAction: runs the move's script up to that frame)"]
    A1 --> A2["position, velocity, pushback, facing, HP, RISC"]
    A2 --> A3["blockstun: always, as recorded"]
    A3 --> A4["action flag words (5), enable / attack masks"]
    A4 --> A5["hitstun: always, as recorded"]
    A5 --> A6["hitstop: always (saved, or worked out from context.csv)"]
    A6 --> A7["tension, burst"]
    A7 --> CAM["Camera: recorded centre/edges, shifted"]
    CAM --> CS{"Camera stopped short here<br/>(by up to 300)?"}
    CS -- yes --> MV["Move both characters by the shortfall"] --> H
    CS -- no --> H["Input history: both sides' three analyzers, in full"]
    H --> PB["Playback: recorded inputs from the next frame;<br/>takeover frame per side"]
    PB --> SN["Snapshot both characters' memory (drift dumps)"]
    SN --> WA["Watch both characters: if a rebuilt move runs to its end,<br/>request CmnActStand (safety net)"]
```

| Measure | Fixes | Where | Found / status |
| --- | --- | --- | --- |
| Wait for both characters to settle | Anything left over from what was playing: a press in the buffer, RC slowdown, a projectile, a block or hit still running, a stage transition, and leftovers not identified yet | `startRep` 1285, `settledNow` 94 | 20 Dec, to confirm in game |
| Stage shift | Situations recorded on another stage | `rebuild` 628 | Dec 2026 |
| Pushback | Block/hitstun slides came out short | `applySide` | 12 Dec |
| Flag words, enable/attack masks | A rebuilt move never ended; frame advantage counted forever | `applySide` | Dec 2026 |
| Input history | A special whose motion was entered before the start came out as a plain button | `rebuild` 670 | 12 Dec |
| Camera shortfall shift | Cornered character pushed out by the screen edge on frame 1 (camera stops short on narrower stages) | `rebuild` 652 | 19 Dec, to confirm in game |
| Hitstop always written | A rep restarted mid-hit froze the next rep's first frames | `applySide`; worked out in `loadFile` 869 | 19 Dec; the freeze after F9 hasn't been seen since |
| Stun counters always written | A block still running into the next rep (a frame-1 back-dash that didn't come out) | `applySide` | 20 Dec, to confirm in game |
| End-of-move watch | A rebuilt move with nothing after it hanging | `actionset::afterFrame` 772 | Dec 2026; suspect in the 19 Dec crash |
| Input fed on the frame it was recorded (not +1) | Every input a frame late | `rebuild` 685 comment, `onInput` | 12 Dec |

**Not put back** (everything the game keeps that isn't in the list above stays as the previous rep left it). Since
20 Dec the wait to settle should keep all but the last two rows from mattering: the game finishes them before the
rebuild.

| Left over | Seen as | Seen |
| --- | --- | --- |
| Blockstun / hitstun counters when the start isn't in stun | Johnny's frame-1 back-dash didn't come out after a rep cut off mid-block; training refilled his HP and meter on frame 1 | 19 Dec ("Another drifter") |
| A press still in the game's buffer (even with the input history restored) | Sol did 5A on frame 1 of "Drifter": his "Another drifter" script pressed P two frames before you switched | 19 Dec, 23:18. (The 2A seen earlier was the dummy's counterattack setting) |
| Roman Cancel slowdown | Both characters frozen on frame 1 of "3RD DRIFTER": Sol had RC'd about 30 frames before you switched | 19 Dec, 23:18 |
| A stage transition (likely a wall break) | Both characters frozen on frame 1 and the stage middle moved (0 or 1,600 instead of 8,000) in 2 of about 60 reps of Ragna's "Drifter" | 19 Dec, 22:18 |
| Other objects (projectiles and the like) | Johnny hit on frame 1 (hitstop 14) on the first rep after loading or saving | 19 Dec ("Drifter") |
| Something that slides a character with velocity and pushback both 0 | Sol's frame-1 position off by 2,000 to 14,000, different each rep; later exactly 15,750 twice, after a cut rep or a switch | 19 Dec ("Another drifter", "Drifter"), cause unknown |
| Training settings (dummy guard, counterattack, HP and meter refill) | The dummy guarding by itself (standing block where the recording crouched; fixed by setting Guard); the dummy's counterattack doing 2A (fixed by turning counterattacks off); HP refilled on frame 1 (Sol at 420 where the recording has 21) and meter building differently, with "Drifter" sliding Johnny 7,175 further on a block at frame 45 on every rep | 19 Dec ("3RD DRIFTER", "Drifter"); the frame-45 slide open |

## 4. The drift check, every frame

```mermaid
flowchart TD
    F["Frame simulated<br/>situation::afterFrame (1495)"] --> ACT{"Situation playing<br/>(not stopped, not waiting to settle), training?"}
    ACT -- no --> END["nothing"]
    ACT -- yes --> TR["traceFrame (1351): keep this frame's full state for the dump"]
    TR --> C{"checkDrift (1449): still checking?<br/>f = frames since rebuild"}
    C -- no --> RS
    C -- yes --> E{"f past the first edited input,<br/>or past context.csv?"}
    E -- yes --> STOP["stop checking for this rep"] --> RS
    E -- no --> CMP["Compare both characters with context.csv row f:<br/>state, action time, y, and x<br/>(x relative to the stage middle, minus the camera shift;<br/>while thrown, x as the game holds it)"]
    CMP --> M{"Both match?"}
    M -- yes --> RS
    M -- no --> Y{"You differ after your takeover frame?"}
    Y -- yes --> OFF["You went off script: stop checking, not a drift"] --> RS
    Y -- no --> DR["DRIFT: log it, status line,<br/>write the dump (at most 3 per load)"] --> RS
    RS{"Span + grading window + 30 frames passed?"}
    RS -- yes --> DUE["reset_due: next tick rebuilds"]
    RS -- no --> END
```

## 5. Proposals and their state

| # | Proposal | State |
| --- | --- | --- |
| 1 | Always write blockstun and hitstun from the recording (like hitstop) | Built 20 Dec, desk-tested; to confirm in game |
| 2 | Wait for both characters to settle before a rebuild (section 2a) | Built 20 Dec, desk-tested (waits, starts when settled, gives up after 120 frames, H cancels the wait); to confirm in game |
| 3 | Switch training settings (dummy guard, counterattacks, refills) while a situation plays, put them back on H | Counterattacks: switched off at the first rep, back on H or closing (training_settings.cpp; situation.cpp startRep, restoreCounters; DRIFT_DIARY 14). Guard: not found (DRIFT_DIARY 12), so each rep start checks the dummy's guard flags and the status line shows DUMMY GUARD ON while they're set. Refills: not probed |
| 4 | Both characters' memory as rebuilt in drift dumps (`drift_*.bin`), compared between reps or against an F10 recording (`memory_diff.py`) | Built 20 Dec, script tested on a real F10 recording |
| 5 | Log objects alive at each rebuild | Folded into 2: a wait that gives up logs what kept it busy, objects included |

Questions for the review:

- With 2 in place, which put-back measures still earn their place? Hitstop, stun and the camera shift are about the
  *recorded* start, so they stay; leftovers from the *previous* rep are handled by waiting.
- Is the end-of-move watch still needed? It forces CmnActStand on a rebuilt move that runs out, and preceded the
  19 Dec crash. Waiting before rebuilds doesn't replace it (it's about the rebuilt move, not the previous rep).
- Is the throw special case in the drift check (x compared as the game holds it while thrown) better than leaving
  throws out of the position check?
