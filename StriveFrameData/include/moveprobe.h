#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

/*
  Move measurer: plays a character's moves in training mode and saves their frame data: the frame viewer's own numbers
  (framebar::currentStats, "frame_viewer" in the file) for each move alone, on hit, on block and on whiff. A plan with
  follow-ups (make_plan.py --cancels) also finds cancel windows, as below; by default plans have none (cancels are
  tested by hand: tools/companion/movefile.py).

  A plan (StriveFrameViewer_library/movedata/plan_<Character>.json, written by tools/movedata/make_plan.py) lists the
  moves to measure and the follow-ups to try out of them, each as facing-relative input frames (RECFLG, the last frame
  holds the button press). M in training mode (offline) measures the character on P1 against P2; M again stops. Each
  try rebuilds both characters standing at the plan's distance and plays the inputs (actionset::rebuild), the dummy
  holding back, down-back or nothing. Results go to movedata/<Character>.json after every move, so a stopped run
  carries on where it left off.

  For every move, on hit, on block and on whiff:
    1. one run of the move alone: when it starts, its active frames, contact, when the attacker can act again, when
       the dummy can, so frame advantage. Block tries standing then crouching guard; whiff puts the dummy far away.
    0. first, each follow-up alone from standing, to learn the action it comes out as. In the tries below a follow-up
       only counts when that action starts (anything else, e.g. two presses read as one input, doesn't).
    2. for every follow-up: tries with its press every 4 frames from the frame after contact (whiff: after the first
       active frame) until the move recovers, stopping at the first that comes out before the attacker could act
       anyway: a cancel. The game buffers a press for a few frames, so every 4 frames can't miss a window (as long as
       the buffer is 3 frames or more). Then two binary searches find the first and last press that still cancels.
       The window is assumed to be one stretch of frames.
       A follow-up pressed too early can be buffered and come out at the window's start, so a window is reported as
       the frames the follow-up can start on.

  A follow-up's inputs start at least 3 frames after the move's press (closer, two presses can be read as one input,
  like a Burst or Faultless Defense). Between tries the game runs on until both characters are standing again (a throw
  or a knockdown has to finish before the next rebuild). Throws aren't probed for follow-ups (nothing cancels a throw).

  Follow-ups are only tried up to frame 100 after the move's press (PROBE_CAP): past that, a move that's still going or
  a window that reaches the cap is marked for checking by hand ("manual"). Supers aren't measured or tried at all
  (long, with effects of their own): the plan lists them for checking by hand.

  Frame numbers count from the press: the frame the button is pressed is frame 1 (as Dustloop counts startup).
  "raw" frames are simulated frames, hitstop included: what a script needs. Dustloop's numbers leave hitstop out, so
  the move frames ("startup", "active", "recovery", "advantage") are counted without it.

  The planner below is pure (no game access): the game layer feeds it runs and it says what to try next. That's what
  the desk test drives with a simulated game.
*/
namespace moveprobe {

// what one simulated frame looked like (both sides; side 0 = the attacker)
struct ProbeSide {
  std::string state;
  bool can_act = false;
  bool in_hitstun = false, in_blockstun = false;
  bool active = false; // hitbox, throw or projectile of the current move
  int hitstop = 0;
  unsigned enable_flag = 0, attack_flag = 0;
};
using ProbeFrame = std::array<ProbeSide, 2>;

struct InputSeq {
  std::string name;              // "6P", "236S", "jump", "dash", "special" (stand-in), ...
  std::string kind;              // normal / special / super / throw / jump / dash / followup
  std::vector<uint16_t> frames;  // facing-relative RECFLG; the last frame is the press
  int distance = 120000;         // moves: how far apart the characters start (position units)
  std::string after;             // followup: only tried out of this move (its base), e.g. "214S" for "214S~K"
  std::vector<std::string> actions; // moves: what it should come out as (empty: not checked). If it comes out as
                                    // something else (f.S as c.S up close), the try is made again from further away
};
// a throw's own action (NmlAtkThrow, NmlAtkAirThrow, NmlAtkBackThrow), not a move that merely has "Throw" in its
// name (Johnny's ThrowCard_A)
bool isThrowAction(const std::string &action);

struct Plan {
  int chara = -1;
  std::string character;
  std::vector<InputSeq> moves, followups;
  int whiff_distance = 1200000;
};

enum class Context { Hit, Block, Whiff };
const char *contextName(Context c);

// one try: what to play, and how long to watch
struct Job {
  int move = -1;               // index into plan.moves
  Context context = Context::Hit;
  int guard = 0;               // dummy input held: 0 none, 4 back, 1 down-back (facing-relative)
  int followup = -1;           // index into plan.followups, -1 = the move alone
  int press = 0;               // follow-up: the raw frame (press = 1) its button lands on
  int distance = 0;
  std::vector<uint16_t> attacker; // inputs per frame from frame 1 (spec side 0)
  int max_frames = 240;
};

// results for one move in one context
struct Window {
  int first = 0, last = 0; // raw frames (press = 1) the follow-up can start on as a cancel
  std::string action;      // what it came out as
};
// the frame viewer's own numbers for a try (framebar::Stats): the frame data the app and report.py use
struct ViewerStats {
  bool valid = false;
  int startup = 0;
  std::vector<std::array<int, 2>> active; // {active frames, frames after} per stretch; the last "after" is the recovery
  int recovery = 0;
  bool has_advantage = false; // after a hit or a block
  int advantage = 0;
};
struct Measured {
  bool done = false, valid = false;
  std::string note;        // why it isn't valid (didn't come out, never connected, couldn't be blocked, ...)
  std::string manual;      // what to check by hand: follow-ups weren't tried past PROBE_CAP frames
  std::string action;      // the move's own action
  std::vector<std::string> states; // the attacker's actions in order (e.g. NmlAtkThrow, ThrowExe)
  int start = 0;           // raw frame the action started (1 = on the press)
  std::vector<std::array<int, 2>> active_raw, active;   // [first, last] per stretch
  int contact_raw = 0;     // raw frame the dummy entered hitstun / blockstun (0 none)
  int actionable_raw = 0;  // first raw frame the attacker can act again
  int dummy_actionable_raw = 0;
  int startup = 0, recovery = 0, total = 0, advantage = 0; // move frames (no hitstop); advantage: + = attacker
  bool has_advantage = false;
  std::string guard;       // block: standing / crouching
  ViewerStats viewer;      // the frame viewer's numbers for the move alone
  std::map<std::string, Window> cancels; // follow-up name -> window (only the ones that cancel)
  std::map<std::string, int> tried;      // follow-up name -> tries used (for the log)
};
struct MoveResult {
  std::array<Measured, 3> ctx; // by Context
};

class Planner {
public:
  // moves named in `skip` were measured in an earlier run (their results stay in the file)
  void start(const Plan &plan, const std::vector<std::string> &skip = {});
  bool finished() const { return finished_; }
  // the next try (call after start / after each result)
  const Job &next() const { return job_; }
  // a try's frames, and the frame viewer's numbers for it (the move alone: they become the context's frame data)
  void result(const std::vector<ProbeFrame> &frames, const ViewerStats &viewer = {});
  const std::vector<MoveResult> &results() const { return results_; }
  // a line for the status bar
  std::string status() const;
  int movesDone() const;
  const Plan &plan() const { return plan_; }
  // a move meant to hit was blocked: the training dummy is set to guard. The move isn't counted; stop and say so
  bool dummyGuards() const { return dummy_guards_; }

private:
  enum class Step { Calibrate, Base, BaseCrouch, Probe, SearchFirst, SearchLast };
  void plan_next();
  void advance_context();
  Job base_job(int move, Context c, int guard) const;
  Job follow_job(int move, Context c, int followup, int press) const;
  bool applies(int move, int followup) const;
  // a follow-up try: the raw frame it started on as a cancel, or 0
  int cancel_start(const std::vector<ProbeFrame> &frames, int press) const;

  Plan plan_;
  std::vector<MoveResult> results_;
  std::vector<bool> skip_;
  std::map<int, int> starts_; // follow-up press -> the raw frame it started on as a cancel (0: it didn't), this search
  std::vector<ProbeFrame> base_[3]; // the move alone, per context (for comparing follow-up tries)
  int extra_distance_ = 0, distance_tries_ = 0; // this move: added to the plan's distance after it came out as another move
  std::vector<std::string> fol_action_; // what each follow-up comes out as on its own ("" = it didn't: not tried)
  int cal_ = 0;
  Job job_;
  bool finished_ = false;
  bool dummy_guards_ = false;
  int move_ = 0, ctx_ = 0, fol_ = 0;
  Step step_ = Step::Base;
  int lo_ = 0, hi_ = 0, found_ = 0, probe_press_ = 0;
  std::vector<int> probes_;    // the presses still to try for this follow-up (every PROBE_STEP frames)
  int last_failed_ = 0;        // the latest probe press that didn't cancel
  Window win_;
};

// measured from frames (exposed for the test)
Measured analyse(const std::vector<ProbeFrame> &frames, int press);

// the movedata JSON for a character (written after every move). `previous`: earlier runs' entries by move name, kept
// as they were (raw JSON objects)
std::string toJson(const Plan &plan, const std::vector<MoveResult> &results, const std::string &game_build,
                   const std::map<std::string, std::string> &previous = {});
// the move entries of an existing movedata file, by name, as raw JSON (for carrying on)
std::map<std::string, std::string> previousMoves(const std::string &text);

// the plan file
bool parsePlan(const std::string &text, Plan &out, std::string &error);

// ---- in the game (moveprobe.cpp), training mode only

bool running();
// M: start measuring P1's moves against P2 (both standing still), or stop; returns the notice
std::wstring toggle();
// at the start of each tick (rebuilds for the next try) and after each simulated frame (records it)
void beforeTick();
void afterFrame();
// the status bar line while measuring ("" otherwise)
std::wstring statusLine();

} // namespace moveprobe
