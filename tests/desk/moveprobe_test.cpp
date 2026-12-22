// The move measurer's planner (moveprobe.h) against a simulated game: a move with known startup, active frames,
// hitstop, hitstun / blockstun and cancel windows (with an input buffer). The planner must find them exactly.
#include "../../StriveFrameData/src/moveprobe_core.cpp"
#include <cassert>
#include <iostream>

using namespace moveprobe;

// ---- the simulated game
// Move "5P" (press frame = startup 1): startup 5, active 3, recovery 8. On contact: 6 frames of hitstop for both,
// then hitstun 14 / blockstun 10 for the dummy. Lows ("2K") must be blocked crouching.
// Cancels (raw frames counted from 5P's press, the frame the follow-up starts on):
//   "special" (236S): on hit or block, from contact until 12 frames after; not on whiff
//   "2K": on hit only, from contact + 6 (after hitstop) to contact + 9
//   "jump": never a cancel
// A follow-up pressed up to 3 frames before its window opens comes out when it opens (buffer); after a window closes
// (but before 5P recovers) it's buffered to when 5P recovers.
struct MoveDef { int startup, active, recovery; bool low; int range; };
const MoveDef P5{5, 3, 8, false, 200000};
const MoveDef K2{6, 2, 10, true, 200000};
const MoveDef LONG{5, 3, 120, false, 200000}; // recovers long after frame 100
const int HITSTOP = 6, HITSTUN = 14, BLOCKSTUN = 10, BUFFER = 3;

struct Sim {
  // what the follow-up's press does: the raw frame (from the first move's press) it starts on
  static int followStart(const std::string &fo, int press, Context c, int contact, int recover) {
    int open = 0, close = -1;
    if (fo == "special" && c != Context::Whiff && contact) { open = contact; close = contact + (recover > 100 ? 200 : 12); }
    if (fo == "2K" && c == Context::Hit && contact) { open = contact + 6; close = contact + 9; }
    if (close >= 0 && press >= open - BUFFER && press <= close) return std::max(press, open);
    return std::max(press, recover); // not a cancel: comes out once 5P has recovered (or later)
  }
};

bool auto_guard = false; // a training dummy set to block everything by itself

// what a follow-up comes out as
std::string followAction(const std::string &name) { return name == "jump" ? "CmnActJumpPre" : name == "2K" ? "NmlAtk2B" : "Special236S"; }

std::vector<ProbeFrame> simulate(const Plan &plan, const Job &job) {
  if (job.followup == -2) { // learning what a follow-up comes out as: it alone, from standing
    std::vector<ProbeFrame> f(static_cast<size_t>(job.max_frames + 1));
    for (auto &x : f) { x[0].state = x[1].state = "CmnActStand"; x[0].can_act = x[1].can_act = true; }
    for (const auto &fo : plan.followups) {
      if (fo.frames != job.attacker) continue;
      const int press = static_cast<int>(fo.frames.size());
      for (int t = press; t < press + 15; ++t) { f[t][0].state = followAction(fo.name); f[t][0].can_act = false; }
      break;
    }
    return f;
  }
  const auto &mv = plan.moves[job.move];
  const MoveDef def = mv.name == "2K" ? K2 : mv.name == "LONG" ? LONG : P5;
  const int a_press = static_cast<int>(mv.frames.size());
  std::vector<ProbeFrame> f(static_cast<size_t>(job.max_frames + 1));
  for (auto &x : f) {
    x[0].state = x[1].state = "CmnActStand";
    x[0].can_act = x[1].can_act = true;
  }
  // "FS": f.S, which comes out as c.S closer than 300000; "ARC": a special that only lands from 250000 to 600000
  const bool in_range = mv.name == "NOHIT" ? false : mv.name == "ARC" ? job.distance >= 250000 && job.distance <= 600000
                      : mv.name == "FS" ? job.distance <= 600000 : job.distance <= def.range;
  const int first_active = a_press + def.startup - 1;
  const bool blocks = auto_guard || (job.guard != 0 && (def.low ? job.guard == 1 : true));
  const int contact = in_range ? first_active : 0; // absolute
  const int stop = contact ? HITSTOP : 0;
  const int end = first_active + def.active + def.recovery + stop; // first actionable (absolute)
  for (int t = a_press; t < end && t < static_cast<int>(f.size()); ++t) {
    f[t][0].state = mv.name == "2K" ? "NmlAtk2B" : mv.name == "236D" ? "NmlAtkThrow" : mv.name == "ARC" ? "ThrowCard_C"
                  : mv.name == "FS" ? (job.distance < 300000 ? "NmlAtk5CNear" : "NmlAtk5CFar") : "NmlAtk5A"; // 236D: a throw up close
    f[t][0].can_act = false;
    const int shifted = t - (contact && t >= contact + stop ? stop : 0);
    f[t][0].active = t >= first_active && shifted < first_active + def.active && !(contact && t > contact && t < contact + stop);
    if (contact && t >= contact && t < contact + stop) f[t][0].hitstop = 1; // hitstop starts on the contact frame, as in game
    if (contact && t > first_active) f[t][0].active = false; // one hit
    if (mv.name == "NOHIT") f[t][0].active = false;          // a hitbox nothing can see (Johnny's cards)
  }
  if (contact) {
    const int stun = blocks ? BLOCKSTUN : HITSTUN;
    for (int t = contact; t < contact + stop + stun && t < static_cast<int>(f.size()); ++t) {
      f[t][1].can_act = false;
      (blocks ? f[t][1].in_blockstun : f[t][1].in_hitstun) = true;
      f[t][1].state = blocks ? (job.guard == 1 ? "CmnActCrouchGuardLoop" : "CmnActMidGuardLoop") : "CmnActNokezoriHighLv2";
    }
  }
  if (job.followup >= 0) {
    const auto &fo = plan.followups[job.followup];
    const int recover_rel = end - a_press + 1, contact_rel = contact ? contact - a_press + 1 : 0;
    const int start_rel = Sim::followStart(fo.name, job.press, job.context, contact_rel, recover_rel);
    const int t0 = a_press + start_rel - 1;
    for (int t = t0; t < std::min<int>(t0 + 20, static_cast<int>(f.size())); ++t) {
      f[t][0].state = followAction(fo.name);
      f[t][0].can_act = false;
    }
  }
  return f;
}

int main() {
  Plan plan;
  plan.chara = 24;
  plan.character = "Johnny";
  plan.moves.push_back({"5P", "normal", {0x10}, 120000, ""});
  plan.moves.push_back({"2K", "normal", {0x2, 0x22}, 120000, ""});
  plan.followups.push_back({"2K", "normal", {0x22}, 0, ""});
  plan.followups.push_back({"special", "special", {0x2, 0x2 | 0x8, 0x8 | 0x40}, 0, ""});
  plan.followups.push_back({"jump", "jump", {0x1}, 0, ""});
  plan.followups.push_back({"214S~K", "followup", {0x20}, 0, "214S"}); // not tried out of 5P or 2K

  Planner p;
  p.start(plan);
  int runs = 0;
  while (!p.finished()) {
    const Job &j = p.next();
    p.result(simulate(plan, j));
    assert(++runs < 2000);
  }
  std::cerr << runs << " runs\n";
  const auto &r = p.results();
  // 5P on hit: startup 5, active 1 (one hit, then the move goes inactive), contact on 5, hitstop not counted
  const Measured &hit = r[0].ctx[0];
  std::cerr << toJson(plan, r, "test") << "\n";
  assert(hit.valid && hit.action == "NmlAtk5A" && hit.startup == 5 && hit.contact_raw == 5);
  assert(hit.active.size() == 1 && hit.active[0][0] == 5);
  assert(hit.actionable_raw == 5 + 3 + 8 + HITSTOP && hit.total == 5 + 3 + 8 - 1);
  assert(hit.has_advantage && hit.advantage == (5 + HITSTOP + HITSTUN) - hit.actionable_raw);
  // the special cancels from contact to contact + 12 (raw), 2K from contact + 6 to + 9 on hit only, jump never
  // (the special's inputs can't start until 3 frames after 5P's press, so it can't come out before frame 6)
  assert(hit.cancels.count("special") && hit.cancels.at("special").first == 6 && hit.cancels.at("special").last == 17);
  assert(hit.cancels.at("special").action == "Special236S");
  assert(hit.cancels.count("2K") && hit.cancels.at("2K").first == 11 && hit.cancels.at("2K").last == 14);
  assert(!hit.cancels.count("jump") && !hit.cancels.count("214S~K") && !hit.tried.count("214S~K"));
  // on block: standing guard works for 5P; the special cancels, 2K doesn't
  const Measured &block = r[0].ctx[1];
  assert(block.valid && block.guard == "standing" && block.cancels.count("special") && !block.cancels.count("2K"));
  assert(block.advantage == (5 + HITSTOP + BLOCKSTUN) - block.actionable_raw);
  // on whiff: no contact, nothing cancels, recovery counted in full
  const Measured &whiff = r[0].ctx[2];
  assert(whiff.valid && !whiff.contact_raw && whiff.cancels.empty() && whiff.total == 5 + 3 + 8 - 1 && whiff.recovery == 8);
  // 2K: a low, blocked crouching; press on frame 2 (after the 2), startup 6
  const Measured &k_block = r[1].ctx[1];
  assert(k_block.valid && k_block.guard == "crouching" && r[1].ctx[0].startup == 6);

  // carrying on: a finished move is skipped and its earlier JSON kept
  const std::string json = toJson(plan, r, "test");
  auto prev = previousMoves(json);
  assert(prev.size() == 2 && prev.count("5P"));
  Planner q;
  q.start(plan, {"5P"});
  assert(q.next().move == 1);
  const std::string again = toJson(plan, q.results(), "test", prev);
  assert(again.find("\"5P\"") != std::string::npos && again.find("\"2K\"") != std::string::npos);

  // what the follow-ups came out as on their own, and none of the windows came from another action
  for (const auto &mr : r)
    for (const auto &m : mr.ctx)
      for (const auto &[name, w] : m.cancels) assert(w.action == followAction(name));

  // a dummy that blocks by itself: the hit test notices and stops (the move isn't counted)
  {
    auto_guard = true;
    Planner g;
    g.start(plan);
    for (int i = 0; i < 20 && !g.dummyGuards(); ++i) g.result(simulate(plan, g.next())); // learning the follow-ups first
    assert(g.dummyGuards() && g.movesDone() == 0);
    auto_guard = false;
  }

  // a projectile: the thrower recovers on frame 20, the card is active 15-40 and hits on frame 35
  {
    std::vector<ProbeFrame> f(61);
    for (int t = 0; t <= 60; ++t) {
      f[t][0].state = f[t][1].state = "CmnActStand";
      f[t][0].can_act = f[t][1].can_act = true;
    }
    for (int t = 1; t < 20; ++t) { f[t][0].state = "ThrowCard_C"; f[t][0].can_act = false; }
    for (int t = 15; t <= 35; ++t) f[t][0].active = true;
    for (int t = 35; t < 50; ++t) { f[t][1].in_blockstun = true; f[t][1].can_act = false; }
    const Measured m = analyse(f, 1);
    assert(m.valid && m.startup == 15 && m.contact_raw == 35 && m.actionable_raw == 20);
    assert(m.recovery == 0 && m.active_raw.size() == 1 && m.active_raw[0][1] == 35);
    assert(m.has_advantage && m.advantage == 50 - 20); // the card hit long after the thrower recovered
  }

  // a long move: follow-ups only tried up to frame 100, the move and any window reaching it flagged for checking by hand
  {
    Plan lp = plan;
    lp.moves = {{"LONG", "special", {0x40}, 120000, ""}};
    Planner q;
    q.start(lp);
    int max_press = 0, n = 0;
    while (!q.finished() && ++n < 3000) {
      const Job &j = q.next();
      if (j.followup >= 0) max_press = std::max(max_press, j.press);
      q.result(simulate(lp, j));
    }
    const Measured &h = q.results()[0].ctx[0];
    assert(max_press <= 100 && h.valid && h.manual.find("recovers after frame 100") != std::string::npos);
    assert(h.cancels.count("special") && h.cancels.at("special").last == 100 && h.manual.find("special window may go on") != std::string::npos);
    std::cerr << "long move ok (" << n << " runs)\n";
  }

  // frame data only: a plan with no follow-ups plays each move once per context (block: once more if standing guard
  // didn't block), and the frame viewer's numbers are what's saved; advantage only after a hit or a block
  {
    Plan fp = plan;
    fp.followups.clear();
    Planner q;
    q.start(fp);
    int runs = 0;
    ViewerStats vs;
    vs.valid = true;
    vs.startup = 5;
    vs.active = {{3, 12}};
    vs.recovery = 12;
    vs.advantage = -2;
    for (; runs < 100 && !q.finished(); ++runs) q.result(simulate(fp, q.next()), vs);
    assert(q.finished());
    assert(runs <= static_cast<int>(fp.moves.size()) * 4);
    const Measured &h = q.results()[0].ctx[0], &w = q.results()[0].ctx[2];
    assert(h.viewer.valid && h.viewer.startup == 5 && h.viewer.has_advantage && h.viewer.advantage == -2);
    assert(w.viewer.valid && !w.viewer.has_advantage);
    const std::string js = toJson(fp, q.results(), "test");
    assert(js.find("\"frame_viewer\": {\"startup\": 5, \"active\": [[3, 12]], \"recovery\": 12, \"advantage\": -2}") != std::string::npos);
    assert(js.find("\"frame_viewer\": {\"startup\": 5, \"active\": [[3, 12]], \"recovery\": 12}") != std::string::npos); // whiff
    std::cerr << "frame data only ok (" << runs << " runs)\n";
  }

  // f.S comes out as c.S up close: tried again from further away until it's f.S; a special that only lands further out
  // (Johnny's arcing card, ThrowCard_C: not a throw) is tried further away until it connects
  {
    Plan dp = plan;
    dp.followups.clear();
    dp.moves = {{"FS", "normal", {0x40}, 120000, "", {"NmlAtk5CFar"}}, {"ARC", "special", {0x2, 0xA, 0x48}, 150000, ""},
                {"P5WRONG", "normal", {0x10}, 120000, "", {"NmlAtk5B"}}};
    Planner q;
    q.start(dp);
    for (int i = 0; i < 200 && !q.finished(); ++i) q.result(simulate(dp, q.next()));
    assert(q.finished());
    const auto &fs = q.results()[0], &arc = q.results()[1], &wrong = q.results()[2];
    assert(fs.ctx[0].valid && fs.ctx[0].action == "NmlAtk5CFar" && fs.ctx[1].valid && fs.ctx[2].valid);
    assert(arc.ctx[0].valid && arc.ctx[0].action == "ThrowCard_C" && arc.ctx[0].manual.empty() && arc.ctx[1].valid);
    assert(!wrong.ctx[0].valid && wrong.ctx[0].note.find("came out as NmlAtk5A (tried up to 520000 apart)") != std::string::npos);
    assert(isThrowAction("NmlAtkThrow") && isThrowAction("NmlAtkAirThrow") && !isThrowAction("ThrowCard_A") && !isThrowAction("ThrowExe"));
    std::cerr << "distance retries ok\n";
  }
  // no active frames seen at all: the whole move is left to be checked by hand at once, no retries
  {
    Plan np = plan;
    np.followups.clear();
    np.moves = {{"NOHIT", "special", {0x2, 0xA, 0x10}, 150000, ""}};
    Planner q;
    q.start(np);
    int runs = 0;
    for (; runs < 50 && !q.finished(); ++runs) q.result(simulate(np, q.next()));
    assert(q.finished() && runs == 1);
    for (const auto &x : q.results()[0].ctx) assert(!x.valid && x.manual.find("no active frames seen") != std::string::npos);
  }

  // a special that comes out as a throw up close (Wild Assault 236D): not counted as its data
  {
    Plan tp = plan;
    tp.moves = {{"236D", "special", {0x2, 0xA, 0x108}, 120000, ""}};
    Planner q;
    q.start(tp);
    for (int i = 0; i < 400 && !q.finished(); ++i) q.result(simulate(tp, q.next()));
    const Measured &h = q.results()[0].ctx[0];
    assert(!h.valid && h.note.find("came out as a throw") != std::string::npos && h.manual.find("check by hand") != std::string::npos);
    // the whole move is left to be checked by hand: no block or whiff runs
    assert(q.finished() && q.results()[0].ctx[1].done && q.results()[0].ctx[2].done && q.results()[0].ctx[2].note.find("throw") != std::string::npos);
  }

  // the plan file
  Plan back;
  std::string err;
  assert(parsePlan(R"({"chara": 24, "character": "Johnny", "moves": [{"name": "5P", "kind": "normal", "frames": [16]}],
    "followups": [{"name": "jump", "kind": "jump", "frames": [1]}]})", back, err) || (std::cerr << err << "\n", false));
  assert(back.moves.size() == 1 && back.moves[0].frames == std::vector<uint16_t>{16} && back.followups[0].name == "jump");
  std::cerr << "moveprobe ok\n";
  return 0;
}
