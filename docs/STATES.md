# Character states: where a rep can start, and where it can be cut

For simplifying the rebuild logic ([REBUILD_AND_DRIFT.md](REBUILD_AND_DRIFT.md)). Two questions decide whether a
state is safe:

- **Start here?** Can a rep's start frame be in this state? The rebuild sets the state, action time, position,
  velocity, pushback, flags, hitstop and (only while in stun) the stun counters, plus both sides' input history. A
  state is safe to start in if that's everything the game needs to continue it exactly.
- **Cut here?** Can a rep be ended (auto-reset, F9, a reload) while a character is in this state, without anything
  carrying into the next rep? The rebuild overwrites the list above; anything else stays.

The game has 156 common states (`ID_CMNACT`, `StriveFrameData/include/arcsys.h` 581), shared by every character, plus
each character's own moves. All 156 are in the appendix with what the current start rule does with them.

**How sure each verdict is**

- **Seen**: shown by tonight's or earlier logs and drift dumps (19 Dec 2026 unless dated).
- **Rule**: follows from how the rebuild works; not yet seen either way.
- **Unknown**: needs a test.

## Summary

| Family | Start here? | Cut here? |
| --- | --- | --- |
| Neutral on the ground (stand, crouch, walk, turn) | **Safe**. Seen: back-walk, crouch and stand-to-crouch starts play clean over many reps ("round 1, 0:23", "round 2, 0:03"). One unexplained exception: Sol's position slid on frame 1 from stand-to-crouch in "Another drifter" | **Safe** if no button was pressed in the last few frames and no attacking objects are alive. Seen: reps cut in neutral carry nothing |
| Dashes on the ground | **Unsafe** by the current rule (a dash keeps momentum it started with). Rule; untested | **Safe** (Rule): the rebuild overwrites position and velocity |
| Jumps, air movement, landing | **Unsafe**. Air states aren't restored reliably by setting them (Dec 2026) | **Safe** (Rule), same as dashes |
| Hitstun on the ground (Nokezori) | **Safe**: stun counter, flags and hitstop are written | **Unsafe**: hitstop carried into the next rep (Seen, fixed by always writing hitstop); the stun counter carries too when the next start isn't in stun (Rule, fix #1) |
| Blocking on the ground | **Safe**. Seen: crouch-block starts play clean when nothing is left over ("round 1, 0:47") | **Unsafe**: cut mid-block, the blockstun ran on into the next rep; Johnny's frame-1 back-dash didn't come out and training refilled his HP and meter ("Another drifter", Seen) |
| Blocking in the air | **Unsafe** (air) | **Unsafe** (Rule, as ground blocking) |
| Recoil (Hajikare) on the ground | Allowed by the current rule. Unknown | **Unsafe** (Rule: stun) |
| Launched / airborne hit reactions | **Unsafe** (air) | **Unsafe** (Rule: hitstop, stun, wall states) |
| Knockdown and getting up, on the ground | **Safe** for the ones the rule allows. Seen: quick-down (Drifter, 180 reps) and back-down-to-stand ("round 1, 0:23") starts. Roll (Korogari) and wall-stick landing are refused unless able to act: the roll was let through by its hitstun until
20 Dec, and crashed the game on the frame after the rebuild (DRIFT_DIARY 15) | Unknown. Sol's 2A on frame 1 after reps that ended with him knocked down turned out to be the dummy's counterattack setting, not the knockdown. Stun-like counters still carry (Rule) |
| Crumple, stagger, dizzy | Refused unless able to act. Unknown | **Unsafe** (Rule: stun) |
| Techs (Ukemi) on the ground | Allowed by the current rule. Unknown | Unknown |
| Thrown | **Unsafe**: not able to act, position held relative to the thrower | **Unsafe** (Rule): the thrower is mid-throw |
| Universal mechanics (burst, RC, blitz, deflect, item) | **Unsafe**: own actions with objects, freezes or slowdown | **Unsafe**. Seen: switching situation about 30 frames after Sol's Roman Cancel froze both characters on the next situation's frame 1 (the slowdown carried over) |
| Rush / wall break / stage transition | **Unsafe**: stage state isn't restored at all | **Unsafe**. Likely seen: two reps of Ragna's "Drifter" started with both characters frozen and the stage middle moved (0 or 1,600 instead of 8,000), as if a stage transition was under way when the rep was cut |
| Round flow and system (entry, win, lose, team change) | **Never** (not part of play) | n/a: a KO ends the round |
| **Character moves** (normals, specials, supers, follow-ups) | Allowed only once the character can act again (the end of a move's recovery). Seen: Johnny's `KAO_SP02_HF_Add` at action time 57 (Drifter). It needs the end-of-move fallback when nothing interrupts it, and that fallback preceded the 19 Dec crash | **Unsafe**: hitstop if it connected, projectiles and other objects, a press still in the buffer (Seen: Sol pressed P two frames before you switched situation, and did 5A on frame 1 of the next one; a leftover object hit Johnny on frame 1 after loading) |

## What this says about the rules

**Starting.** Every safe family is in one of three groups: neutral on the ground, stun on the ground (hit or block),
or knocked down on the ground. The current rule gets there with name matching ("contains Down, Bound, Guard, ...")
plus "able to act". Name matching lets through states that aren't reactions:

| Let through by name matching | What it is |
| --- | --- |
| `CmnActGuardCancelAttack` | An attack (contains "Guard") |
| `CmnActRushFinishDown` | Part of a wall break (contains "Down") |
| `CmnActGuardLanding` | Landing after an air block (contains "Guard"; landings are otherwise refused) |
| Any character move that's actionable (`KAO_SP02_HF_Add@57`) | An own move, kept alive by the end-of-move fallback |

**Simplest rule (proposal):** start only in an explicit list of common states: the neutral, ground-stun and
ground-knockdown families above. Never in a character move. That replaces the name matching with one list, and makes
the end-of-move fallback unnecessary: it only exists for rebuilt moves with nothing after them.

**Cutting.** Every family is safe to cut except stun, knockdown, throws, mechanics and character moves, and what they
leave behind is always one of: hitstop, stun counters, a press still in the buffer, objects, RC slowdown, a stage transition. **Rule (built 20 Dec, to confirm in game):**
rebuild only once both characters have been on the ground, able to act, out of stun, hitstop and slowdown, with no
object with a hitbox alive, for 10 frames in a row; at most 2 s ("wait it out", REBUILD_AND_DRIFT.md section 2a). The next start's own hitstop and stun still get written, since that's the
recording, not a leftover.

To test: the Unknown rows (recoil, techs, roll, crumple), and whether starting in a dash is as unsafe as the rule
assumes.

## Appendix: every common state

The family each state is in, and what `actionset::rebuildable` (`StriveFrameData/src/action_set.cpp` 245) does with it
today. "Allowed as a reaction" also requires being on the ground; "only if able to act" is decided per frame.

**Neutral on the ground**

| State | Current start rule |
| --- | --- |
| `CmnActStand` | only if able to act |
| `CmnActStandTurn` | only if able to act |
| `CmnActStand2Crouch` | only if able to act |
| `CmnActCrouch` | only if able to act |
| `CmnActCrouchTurn` | only if able to act |
| `CmnActCrouch2Stand` | allowed as a reaction (if on the ground) |
| `CmnActFWalk` | only if able to act |
| `CmnActBWalk` | only if able to act |

**Dashes on the ground**

| State | Current start rule |
| --- | --- |
| `CmnActFDash` | refused (jump, landing or dash) |
| `CmnActFDashStop` | refused (jump, landing or dash) |
| `CmnActBDash` | refused (jump, landing or dash) |
| `CmnActBDashStop` | refused (jump, landing or dash) |

**Jumps, air movement, landing**

| State | Current start rule |
| --- | --- |
| `CmnActJumpPre` | refused (jump, landing or dash) |
| `CmnActJump` | refused (jump, landing or dash) |
| `CmnActJumpLanding` | refused (jump, landing or dash) |
| `CmnActLandingStiff` | refused (jump, landing or dash) |
| `CmnActAirFDash` | refused (jump, landing or dash) |
| `CmnActAirBDash` | refused (jump, landing or dash) |
| `CmnActAirTurn` | only if able to act |

**Hitstun on the ground**

| State | Current start rule |
| --- | --- |
| `CmnActNokezoriHighLv1` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriHighLv2` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriHighLv3` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriHighLv4` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriHighLv5` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriLowLv1` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriLowLv2` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriLowLv3` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriLowLv4` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriLowLv5` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriCrouchLv1` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriCrouchLv2` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriCrouchLv3` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriCrouchLv4` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriCrouchLv5` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriBottomLv1` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriBottomLv2` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriBottomLv3` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriBottomLv4` | allowed as a reaction (if on the ground) |
| `CmnActNokezoriBottomLv5` | allowed as a reaction (if on the ground) |

**Blocking on the ground**

| State | Current start rule |
| --- | --- |
| `CmnActMidGuardPre` | allowed as a reaction (if on the ground) |
| `CmnActMidGuardLoop` | allowed as a reaction (if on the ground) |
| `CmnActMidGuardEnd` | allowed as a reaction (if on the ground) |
| `CmnActHighGuardPre` | allowed as a reaction (if on the ground) |
| `CmnActHighGuardLoop` | allowed as a reaction (if on the ground) |
| `CmnActHighGuardEnd` | allowed as a reaction (if on the ground) |
| `CmnActCrouchGuardPre` | allowed as a reaction (if on the ground) |
| `CmnActCrouchGuardLoop` | allowed as a reaction (if on the ground) |
| `CmnActCrouchGuardEnd` | allowed as a reaction (if on the ground) |
| `CmnActGuardLanding` | allowed as a reaction (if on the ground) |

**Blocking in the air**

| State | Current start rule |
| --- | --- |
| `CmnActAirGuardPre` | allowed as a reaction (if on the ground) |
| `CmnActAirGuardLoop` | allowed as a reaction (if on the ground) |
| `CmnActAirGuardEnd` | allowed as a reaction (if on the ground) |

**Recoil (Hajikare)**

| State | Current start rule |
| --- | --- |
| `CmnActHajikareStand` | allowed as a reaction (if on the ground) |
| `CmnActHajikareCrouch` | allowed as a reaction (if on the ground) |
| `CmnActHajikareAir` | allowed as a reaction (if on the ground) |

**Launched / airborne hit reactions**

| State | Current start rule |
| --- | --- |
| `CmnActBDownUpper` | allowed as a reaction (if on the ground) |
| `CmnActBDownUpperEnd` | allowed as a reaction (if on the ground) |
| `CmnActBDownDown` | allowed as a reaction (if on the ground) |
| `CmnActFDownUpper` | allowed as a reaction (if on the ground) |
| `CmnActFDownUpperEnd` | allowed as a reaction (if on the ground) |
| `CmnActFDownDown` | allowed as a reaction (if on the ground) |
| `CmnActVDownUpper` | allowed as a reaction (if on the ground) |
| `CmnActVDownUpperEnd` | allowed as a reaction (if on the ground) |
| `CmnActVDownDown` | allowed as a reaction (if on the ground) |
| `CmnActBlowoff` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffUpper90` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffUpper60` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffUpper30` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffDown30` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffDown60` | allowed as a reaction (if on the ground) |
| `CmnActBlowoffDown90` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiUpper` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiVert` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiVertEnd` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiSide` | allowed as a reaction (if on the ground) |
| `CmnActWallBound` | allowed as a reaction (if on the ground) |
| `CmnActWallBoundDown` | allowed as a reaction (if on the ground) |
| `CmnActWallHaritsuki` | only if able to act |
| `CmnActFloatDamage` | only if able to act |
| `CmnActExDamage` | only if able to act |
| `CmnActZSpin` | only if able to act |

**Knockdown and getting up (on the ground)**

| State | Current start rule |
| --- | --- |
| `CmnActBDownBound` | allowed as a reaction (if on the ground) |
| `CmnActBDownLoop` | allowed as a reaction (if on the ground) |
| `CmnActBDown2Stand` | allowed as a reaction (if on the ground) |
| `CmnActFDownBound` | allowed as a reaction (if on the ground) |
| `CmnActFDownLoop` | allowed as a reaction (if on the ground) |
| `CmnActFDown2Stand` | allowed as a reaction (if on the ground) |
| `CmnActVDownBound` | allowed as a reaction (if on the ground) |
| `CmnActVDownLoop` | allowed as a reaction (if on the ground) |
| `CmnActQuickDown` | allowed as a reaction (if on the ground) |
| `CmnActQuickDown2Stand` | allowed as a reaction (if on the ground) |
| `CmnActKorogari` | only if able to act |
| `CmnActSlideDown` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiLand` | allowed as a reaction (if on the ground) |
| `CmnActKirimomiLandEnd` | allowed as a reaction (if on the ground) |
| `CmnActWallHaritsukiLand` | only if able to act |
| `CmnActWallHaritsukiGetUp` | only if able to act |
| `CmnActExDamageLand` | only if able to act |
| `CmnActRushFinishDown` | allowed as a reaction (if on the ground) |

**Crumple, stagger, dizzy**

| State | Current start rule |
| --- | --- |
| `CmnActHizakuzure` | only if able to act |
| `CmnActJitabataLoop` | only if able to act |
| `CmnActKizetsu` | only if able to act |

**Techs (Ukemi)**

| State | Current start rule |
| --- | --- |
| `CmnActUkemi` | allowed as a reaction (if on the ground) |
| `CmnActLandUkemi` | allowed as a reaction (if on the ground) |
| `CmnActVUkemi` | allowed as a reaction (if on the ground) |
| `CmnActFUkemi` | allowed as a reaction (if on the ground) |
| `CmnActBUkemi` | allowed as a reaction (if on the ground) |

**Thrown**

| State | Current start rule |
| --- | --- |
| `CmnActLockWait` | only if able to act |
| `CmnActLockReject` | only if able to act |
| `CmnActAirLockWait` | only if able to act |
| `CmnActAirLockReject` | only if able to act |

**Universal mechanics (burst, RC, blitz/deflect...)**

| State | Current start rule |
| --- | --- |
| `CmnActBurst` | only if able to act |
| `CmnActRomanCancel` | only if able to act |
| `CmnActItemUse` | only if able to act |
| `CmnActGuardCancelAttack` | allowed as a reaction (if on the ground) |
| `CmnActMikiwameMove` | only if able to act |
| `CmnActShotHajiki` | only if able to act |
| `CmnActHomingDash` | refused (jump, landing or dash) |
| `CmnActHomingDashCurve` | refused (jump, landing or dash) |
| `CmnActHomingDashBrake` | refused (jump, landing or dash) |
| `CmnActLimitBurst` | only if able to act |
| `CmnActSparkingBurst` | only if able to act |

**Rush / wall break / stage transition**

| State | Current start rule |
| --- | --- |
| `CmnActRushStart` | only if able to act |
| `CmnActRushRush` | only if able to act |
| `CmnActRushFinish` | only if able to act |
| `CmnActRushFinishChaseLand` | only if able to act |
| `CmnActRushFinishChaseAir` | only if able to act |
| `CmnActRushFinishChaseEnd` | only if able to act |
| `CmnActRushFinishChange` | only if able to act |
| `CmnActRushSousai` | only if able to act |
| `CmnActRushSousaiPrimary` | only if able to act |
| `CmnActRushRejectWait` | only if able to act |
| `CmnActRushFinishDamage` | only if able to act |
| `CmnActFuttobiFinish` | only if able to act |
| `CmnActFuttobiBGTrans` | only if able to act |
| `CmnActEnterAfterDestruction` | only if able to act |
| `CmnActEnterAfterBGTransLeftIn` | only if able to act |
| `CmnActEnterAfterBGTransRightIn` | only if able to act |

**Round flow and system**

| State | Current start rule |
| --- | --- |
| `CmnActEntry` | only if able to act |
| `CmnActEntryWait` | only if able to act |
| `CmnActSubEntry` | only if able to act |
| `CmnActEntryToStand1P` | only if able to act |
| `CmnActEntryToStand2P` | only if able to act |
| `CmnActRoundWin` | only if able to act |
| `CmnActMatchWin` | only if able to act |
| `CmnActLose` | only if able to act |
| `CmnActResultWin` | only if able to act |
| `CmnActResultLose` | only if able to act |
| `CmnActSpecialFinishWait` | only if able to act |
| `CmnActHide` | only if able to act |
| `CmnActChangeEnter` | only if able to act |
| `CmnActChangeEnterCutscene` | only if able to act |
| `CmnActChangeEnterCutsceneRecv` | only if able to act |
| `CmnActChangeEnterAttack` | only if able to act |
| `CmnActChangeEnterStiff` | only if able to act |
| `CmnActChangeLeave` | only if able to act |

