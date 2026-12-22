# Situation Library companion app

A local web app over the mod's library folder (`<Win64>\StriveFrameViewer_library`). Browse and search situations, edit
names, notes, tags and what each character does as the CPU after its script, edit the input scripts as Eddienput text or on a
frame timeline, build decks for the in-game L panel, and export or import situations as zip files.

## Start it

Double-click `start_companion.bat`, or run `python server.py`. It needs Python 3.9 or newer and nothing else. Your
browser opens at http://127.0.0.1:8765. It only listens on this computer.

The first time, if your game isn't in the default Steam folder, point it at the library once:

    python server.py --library "D:\SteamLibrary\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library"

The path is remembered in `companion_config.json`.

## Working with the game

The app and the mod only share files, so the game can stay open:

- **Play ingame** (on a situation, or on a deck item) loads the version shown (Original or a variant) in the game within
  half a second: training mode, with the same two characters loaded (either side). The game's answer appears as a
  notice in the app. "No answer from game" means the game isn't in training mode, or (after an update) the mod hasn't
  been rebuilt: the mod tells the app it's there every 2 s (`game_status.json`).
- Saving a script, timing, CPU setting or grading for the situation the game has loaded: the game loads it by itself
  (the rep starts again) and the app says "loaded in the game".
- Names and decks: the L panel shows them the next time it opens. Left/Right switch decks there.
- Deleting removes the situation for good (the app asks first): make it again from its replay if you need it.

## Finding a situation

Pick who you play at the top of the sidebar, then the opponent: every character is listed, the mirror first, with how
many situations each matchup has. Situations are neutral (P1 and P2 as recorded), so a matchup shows whichever side each
character was on. Searching lists matches from the whole library. **New situation** makes one from scratch: put both
characters anywhere on the stage, then write their scripts.

## Original and variants

The **Original** can be edited, and **Reset to original** always puts the recording back. **Add new variant** makes a
copy to change while keeping the Original as it is: a variant has its own scripts (`v1_p1_<Character>.txt`, ...), takeover and end frames, CPU settings ("after this script")
and grading conditions; its scripts have no notes about the recording. Make as many as you want; **Reset to original**
puts a character's original inputs back in a variant. In game, Enter on a situation lists the Original and its variants
to pick from, and a deck can hold just one variant.

Situations whose scripts were edited before variants existed are sorted out the first time the app opens them: the
edits become the variant "Edit" and the Original goes back to how it was recorded.

Situations in the old format show **Old format** and can't be edited until the game converts them: open the L panel in
training with that matchup.

## Scripts and mixups

Each character has its own script tab. Practising as a character, its script plays for you until the takeover; as the
CPU, all of it plays, then its "after this script" setting.

To make a mixup, select the frame where the options should start and press **Make a mixup**: the script becomes two
options (Option 1 and a copy, Option 2). Each option has a lane under the ruler; they share every frame before the green
line and go their own way after it. Click an option (its button or its lane) to edit it, double-click to rename it (the
name is what grading's "when ... comes up" uses), and set its **Weight**: how often it comes up against the others,
0 = never (kept but off, as in Eddienput). **Add an option** copies the one you're on; **Start options here** moves the
green line to the selected frame (later than now: the other options take this one's frames up to there). Frames
before the green line are shared, so editing them in any option edits them in all. One option is picked at random per rep. In the script it's `startmix` / `option
<weight>` / `endmix`, with the shared frames written once before it. Scripts with a loop or more than one mixup are
edited as text.

## The combo console

While editing a script, select the frame to start on and type a combo in numpad notation in the console bar under the
mixup options; Enter writes it there (over what was there, one Undo step), timed from the character's measured move
data. The timeline previews it as you type: where the inputs go (blue), each move's active frames (red) and when it
can act again (green).

| Write | Means |
| --- | --- |
| `6P` | a clean 6P (a motion's directions one frame each, the last with the button) |
| `5P > 2K` | link: 2K as soon as it can come out: a gatling if 5P has one into it, else once 5P recovers |
| `6P xx 236S` | cancel: on the first frame 6P can cancel into 236S (refused if it can't) |
| `5K(block) > 2D` | what happens to that move, when it isn't the default chosen next to the console (Moves hit / are blocked / whiff) |
| `dl5` | wait 5 frames more than the earliest (`5K > dl3 2D`); at the start, before the first move |
| `dash` `66` `jc` `dc` `RC` | dash macro (Dash button), dash by double tap, jump cancel, dash cancel, Roman Cancel |
| `9` `8` `7` | jump forward / up / back |
| `214S~K` | a special's follow-up |

Tab completes a move (again for the next match), Up brings back the last line. A move with no measured data can't time
what comes after it: write a `dl` before the next move (frames after its press). `S` alone is refused: write `c.S` or
`f.S` (the game picks by distance, so the one you get depends on spacing). Moves are measured at a fixed distance, so
in a situation where they connect later (or whiff), add a `dl`. **Insert move** (next to the console) puts one move on the selected frame, picked from a searchable list showing
each move's startup and block advantage; only characters with move data have it. Moves pressed while the move before
is still busy are fine inside one of its cancel windows (on hit, block or whiff: any), and get an orange warning
otherwise, with the earliest frame they could come out; they're still written. A button pressed during a move that
has it as a follow-up is that follow-up (S during 214S is 214S~S). Edits made by hand on the timeline are checked the
same way and marked orange. The arrow keys move the selection a frame at a time (Ctrl: 10 frames; Shift moves its end), and
`:` on the timeline moves it by a number of frames (-5, 12); the timeline scrolls to keep it in view, and the
selection's length shows under the timeline.

Everything saves by itself a moment after you stop changing it (the situation's name, notes and tags, the script,
the takeover and end frames, whether anyone takes over, start positions and tension, grading, decks), and the game loads it; the
line next to each part says Saved, or why not (a script that doesn't parse waits until it does). Leaving a box saves
it at once, Enter leaves the name box, and Ctrl+S saves the script at once. The original can be edited like any variant;
**Set starting positions** opens the stage to drag both characters (or pick a preset), and the tension boxes set
each one's starting meter in percent; both are shared by every variant, and moving the characters past each other turns
both round. **Reset to original** puts the recording back (inputs, timing, start positions and tension). **Takeover** starts unticked on a new
recording (unless you pressed I while tagging), so both characters play their scripts and you can watch it before
choosing where to take over; tick it to take over at the takeover frame. Cancels come from the character's move file
(`data/moves/`, tested by hand): a cancel it doesn't list is refused, and one still marked as a draft shows "(draft)".
Without a move file the measured cancels are used. Link timing comes from the measured frame data (`data/movedata/`,
else the library's latest measurement). See `tools/movedata/README.md`.

## Grading

Grading turns a situation into a drill. **Conditions when you practise as** switches between the two characters: each
has its own conditions, and mixup names belong to the other character's script (the CPU's). Each condition reads as a
sentence: who, the move (search any move either character has, by name or input: "Bomb-Bomb Chocolat 214H", "f.S"),
"should", a "not" you click (red when on), then what happens to it: "Johnny's Deal 236S should be blocked". The arrow opens the rest: guard
stance, hit number, counter hit, the frame window and what it counts from, the text shown in game, and an anchor name
(name a condition and later conditions can count their frames from the moment it happens). **Add from timeline
selection** turns selected frames into a condition: the move there (recorded on the original; worked out from the inputs
in a variant), the frames as the window, and, on one of the CPU's mixup options, "applies when that option comes up".
A throw connects or whiffs (it can't be blocked).

A move no recording has shown yet can't be recognised by the game, and the app says so: tag or record a situation
where it's used. Move names come from Dustloop plus the app's own table (`data/names/`, see the README there) and what
it learns from the library's recordings; nobody has to name moves by hand.

## Keys and buttons

### Timeline

Click a frame to select it, drag across frames (or Shift+click) to select several, then:

| Key | Does |
| --- | --- |
| 1-9 | Set the direction, relative to the character's facing; the same direction again clears it. 5 = neutral (shown blank) |
| P K S H D | Toggle that button |
| Shift+D | Toggle Dash |
| R | Toggle RC |
| Delete or Backspace | Clear the frames |
| Left / Right | Move the selection a frame (Ctrl: 10 frames). The timeline scrolls to keep it in view |
| Shift+Left / Shift+Right | Move the end of the selection (Ctrl: 10 frames) |
| `:` | Move the selection by a number of frames: type it (-5, 12), Enter moves, Escape cancels |
| Ctrl+Z | Undo |
| Ctrl+S | Save the script now, from anywhere on the page (it doesn't toggle S) |

Buttons under the timeline: **Insert frame** (an empty frame before the selection, or at the end), **Remove frames**
(the selected ones), **Trim after selection** (everything after it), **Undo**, **Reset to original**. **From
selection** next to the takeover and end frames sets them from the selection's first frame and after its last frame.
Clicking an option's lane edits that option; double-clicking its button renames it.

### Combo console

| Key | Does |
| --- | --- |
| Enter | Write the line from the selected frame (one Undo step) |
| Tab | Complete the move being typed (again for the next match) |
| Up | Bring back the last line |

### Situation details

Enter in the name or tags box saves it and leaves the box; leaving any box saves it.

**Show the original underneath** outlines the recorded buttons and shows the recorded direction faintly wherever the
script differs from what was recorded. The blue line is where you take over, the red one where the situation ends.
