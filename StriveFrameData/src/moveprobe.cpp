// The move measurer in the game (moveprobe.h): M in training mode. Each try rebuilds both characters standing at the
// plan's distance (actionset::rebuild), plays the attacker's inputs and the dummy's guard, records every frame until
// both can act again, and hands the frames to the planner (moveprobe_core.cpp).
#include "moveprobe.h"
#include "json_lite.h"
#include <algorithm>
#include "action_set.h"
#include "arcsys.h"
#include "event_log.h"
#include "framebar.h"
#include "situation.h"
#include "version.h"
#include <DynamicOutput/Output.hpp>
#include <climits>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;
namespace fs = std::filesystem;

namespace {

struct Run {
  bool active = false;      // measuring
  bool need_start = false;  // rebuild for the next try at the start of the next tick
  bool collecting = false;  // watching a try
  bool settling = false;    // after a try: the game runs on until both stand again (a throw, a knockdown) before the next
  int settle_frames = 0, settled = 0;
  bool waiting = false;     // between characters: start by itself when P1 is one that still needs measuring
  int wait_tick = 0;
  std::wstring left;        // the characters still to measure (for the status bar)
  moveprobe::Planner planner;
  std::map<std::string, std::string> previous; // earlier runs' results, kept in the file
  std::array<actionset::SideState, 2> neutral; // both characters standing, as they were when M was pressed
  std::vector<moveprobe::ProbeFrame> frames;
  bool busy_seen = false;   // the attacker has been unable to act during this try
  int calm = 0;             // frames in a row both could act (after busy)
  int saved_moves = 0;
  fs::path file;
} run;

std::wstring widen(const std::string &s) { return std::wstring(s.begin(), s.end()); }

std::string readAll(const fs::path &p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void save() {
  const std::string text = moveprobe::toJson(run.planner.plan(), run.planner.results(), GAME_BUILD, run.previous);
  const fs::path tmp = run.file.string() + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << text;
  }
  std::error_code ec;
  fs::rename(tmp, run.file, ec);
}

void stop(const std::wstring &why) {
  if (run.active) actionset::stopPlayback();
  run.active = run.need_start = run.collecting = run.settling = false;
  if (!why.empty()) send<LogLevel::Verbose>(STR("[moveprobe] {}\n"), why);
}

} // namespace

// the characters with a plan whose measurements aren't complete, as "Sol, Ky, ..."
static std::wstring stillToMeasure() {
  std::wstring out;
  std::error_code ec;
  const fs::path dir = situation::libraryPath() / "movedata";
  for (const auto &e : fs::directory_iterator(dir, ec)) {
    const std::string fn = e.path().filename().string();
    if (fn.rfind("plan_", 0) != 0 || e.path().extension() != ".json") continue;
    moveprobe::Plan plan;
    std::string error;
    if (!moveprobe::parsePlan(readAll(e.path()), plan, error)) continue;
    const auto done = moveprobe::previousMoves(readAll(dir / (plan.character + ".json")));
    size_t n = 0;
    for (const auto &m : plan.moves) n += done.count(m.name);
    if (n < plan.moves.size()) out += (out.empty() ? L"" : L", ") + widen(plan.character);
  }
  return out;
}

// start measuring P1 (quiet: when waiting between characters, say nothing unless it starts)
static std::wstring startMeasuring(asw_engine *engine, bool quiet, bool &started) {
  started = false;
  const int chara = engine->players[0].entity->chara_id;
  const std::string name = situation::characterFolder(chara);
  const fs::path dir = situation::libraryPath() / "movedata";
  const fs::path plan_file = dir / ("plan_" + name + ".json");
  moveprobe::Plan plan;
  std::string error;
  const std::string text = readAll(plan_file);
  if (text.empty()) return quiet ? L"" : L"No plan for " + widen(name) + L" (make one with tools/movedata/make_plan.py)";
  if (!moveprobe::parsePlan(text, plan, error)) return L"Plan: " + widen(error);
  if (plan.chara != chara) return L"The plan is for another character";
  for (int s = 0; s < 2; ++s) {
    run.neutral[s] = actionset::readSide(engine, s);
    if (run.neutral[s].state != "CmnActStand" || !run.neutral[s].can_act) {
      return quiet ? L"" : L"Both characters must be standing still (P1 measures, P2 is the dummy)";
    }
  }
  run.file = dir / (name + ".json");
  run.previous = moveprobe::previousMoves(readAll(run.file));
  // moves measured while the training dummy guarded by itself (before the measurer checked for it): measure again
  for (auto it = run.previous.begin(); it != run.previous.end();) {
    if (it->second.find("the dummy blocked it") != std::string::npos) it = run.previous.erase(it);
    else ++it;
  }
  // carry on: skip moves measured before, unless the plan now plays them with other inputs, they were measured before
  // the frame viewer's numbers were saved, or they came out as another move than the plan expects (f.S as c.S): measure
  // those again. Moves left to be checked by hand ("manual") stay as they are
  std::vector<std::string> skip;
  for (auto it = run.previous.begin(); it != run.previous.end();) {
    jsonlite::Value v;
    std::string perr;
    std::vector<uint16_t> frames;
    if (jsonlite::Parser(it->second).parse(v, perr)) {
      for (const auto &x : v["frames"].arr) frames.push_back(static_cast<uint16_t>(x.asInt()));
    }
    const auto mv = std::find_if(plan.moves.begin(), plan.moves.end(), [&](const auto &m) { return m.name == it->first; });
    bool wrong_move = false;
    if (mv != plan.moves.end() && !mv->actions.empty()) {
      for (const char *ctx : {"hit", "block"}) {
        const std::string a = v[ctx]["action"].asString();
        if (!a.empty() && std::find(mv->actions.begin(), mv->actions.end(), a) == mv->actions.end()) wrong_move = true;
      }
    }
    const bool by_hand = it->second.find("\"manual\"") != std::string::npos;
    const bool no_viewer = it->second.find("\"frame_viewer\"") == std::string::npos && !by_hand;
    if (mv != plan.moves.end() && (mv->frames != frames || no_viewer || wrong_move)) {
      it = run.previous.erase(it);
      continue;
    }
    skip.push_back(it->first);
    ++it;
  }
  run.planner.start(plan, skip);
  if (run.planner.finished()) {
    return quiet ? L"" : L"Every move in " + widen(name) + L"'s plan is measured already (" + run.file.filename().wstring() + L")";
  }
  situation::close();
  started = true;
  run.waiting = false;
  run.active = true;
  run.need_start = true;
  run.saved_moves = run.planner.movesDone();
  return std::format(L"Measuring {}: {} moves on hit, block and whiff. M stops (it carries on later)", widen(name),
                     plan.moves.size() - skip.size());
}

bool moveprobe::running() { return run.active; }

std::wstring moveprobe::toggle() {
  if (run.active) {
    const int done = run.planner.movesDone();
    stop(L"stopped");
    return std::format(L"Measuring stopped ({} of {} moves saved; M again carries on)", done, run.planner.plan().moves.size());
  }
  if (run.waiting) {
    run.waiting = false;
    return L"Stopped waiting for the next character";
  }
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  bool started = false;
  const std::wstring text = startMeasuring(engine, false, started);
  if (!started) {
    // P1 is measured already (or has no plan): wait for one that isn't, if there's any left
    run.left = stillToMeasure();
    if (!run.left.empty() && text.find(L"standing still") == std::wstring::npos) {
      run.waiting = true;
      return text + L". Waiting for the next character on P1: " + run.left;
    }
  }
  return text;
}

void moveprobe::beforeTick() {
  if (!run.active || !run.need_start) return;
  run.need_start = false;
  const Job &job = run.planner.next();
  actionset::RebuildSpec spec;
  spec.side = run.neutral;
  auto &a = spec.side[0], &d = spec.side[1];
  a.pos_x = -job.distance / 2;
  d.pos_x = job.distance - job.distance / 2;
  a.facing = 0; // facing right, towards the dummy
  d.facing = 1;
  a.tension = 10000; // supers need meter
  a.action_time = d.action_time = 1;
  a.vel_x = a.vel_y = d.vel_x = d.vel_y = 0;
  spec.camera.stage_recorded = true;
  spec.camera.stage_mid = 0;
  spec.camera.recorded = false;
  spec.map0 = 0;
  spec.inputs_relative = true;
  const uint16_t guard = job.guard == 4 ? 0x4 : job.guard == 1 ? (0x2 | 0x4) : 0; // back / down-back, facing-relative
  for (int i = 0; i < job.max_frames; ++i) {
    const uint16_t in = i < static_cast<int>(job.attacker.size()) ? job.attacker[i] : 0;
    spec.inputs.push_back({in, guard});
  }
  spec.label = L"moveprobe";
  const std::wstring error = actionset::rebuild(spec);
  if (!error.empty()) {
    stop(L"rebuild failed: " + error);
    situation::notifyText(L"Measuring stopped: " + error);
    return;
  }
  run.frames.clear();
  run.busy_seen = false;
  run.calm = 0;
  run.collecting = true;
}

void moveprobe::afterFrame() {
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return;
  // between characters: once a second, start if P1 is a character that still needs measuring and both stand still
  if (run.waiting && !run.active && ++run.wait_tick % 60 == 0) {
    bool started = false;
    const std::wstring text = startMeasuring(engine, true, started);
    if (started) situation::notifyText(text);
    return;
  }
  // after a try: let the game finish what's going on (throw animations, knockdowns, the throw link between the two)
  // until both have stood still for 25 frames (or 10 s), then rebuild for the next try. 25: past the frame viewer's 20
  // idle frames that end its combo, so each try starts a fresh line on the frame bar (and fresh numbers)
  if (run.active && run.settling) {
    bool calm = true;
    for (int s = 0; s < 2; ++s) {
      const auto side = actionset::readSide(engine, s);
      calm = calm && side.state == "CmnActStand" && side.can_act;
    }
    run.settled = calm ? run.settled + 1 : 0;
    if (run.settled >= 25 || ++run.settle_frames > 600) {
      run.settling = false;
      run.need_start = true;
    }
    return;
  }
  if (!run.active || !run.collecting) return;
  const int f = actionset::framesSinceRebuild();
  if (f < 0) {
    stop(L"the battle restarted");
    situation::notifyText(L"Measuring stopped: the battle restarted (M carries on)");
    return;
  }
  const events::EvFrame ev = event_log::readFrame(engine);
  ProbeFrame pf;
  for (int s = 0; s < 2; ++s) {
    const auto &x = ev.side[s];
    auto &p = pf[s];
    p.state = x.state;
    p.can_act = x.can_act;
    p.in_hitstun = x.in_hitstun;
    p.in_blockstun = x.in_blockstun;
    p.active = x.hitbox_active || x.projectile_active;
    p.hitstop = x.hitstop;
    const auto side = actionset::readSide(engine, s);
    p.enable_flag = side.enable_flag;
    p.attack_flag = side.attack_flag;
  }
  if (static_cast<int>(run.frames.size()) <= f) run.frames.resize(static_cast<size_t>(f) + 1);
  run.frames[f] = pf;
  // done when both have been able to act for a few frames after the attacker was busy, with nothing of the attacker's
  // still active (a projectile can still be travelling after the thrower recovers), or the frames run out
  if (!pf[0].can_act) run.busy_seen = true;
  const bool calm = pf[0].can_act && !pf[0].active && pf[1].can_act && !pf[1].in_hitstun && !pf[1].in_blockstun;
  run.calm = calm ? run.calm + 1 : 0;
  const Job &job = run.planner.next();
  const bool past_inputs = f > static_cast<int>(job.attacker.size()) + 2;
  if (!((run.busy_seen && run.calm >= 3 && past_inputs) || f >= job.max_frames)) return;
  run.collecting = false;
  actionset::stopPlayback();
  // the frame viewer's own numbers for the try (framebar.h): the frame data that gets saved
  ViewerStats vs;
  const framebar::Stats fb = framebar::currentStats(0);
  vs.valid = fb.valid;
  vs.startup = fb.startup;
  for (const auto &[act, after] : fb.actives) vs.active.push_back({act, after});
  vs.recovery = fb.actives.empty() ? 0 : fb.actives.back().second;
  vs.advantage = fb.advantage;
  run.planner.result(run.frames, vs);
  if (run.planner.dummyGuards()) {
    stop(L"the training dummy guards by itself");
    situation::notifyText(L"Measuring stopped: the dummy blocked a hit test. Set the training dummy's Guard to none, then M carries on");
    return;
  }
  if (run.planner.movesDone() != run.saved_moves || run.planner.finished()) {
    run.saved_moves = run.planner.movesDone();
    save();
  }
  if (run.planner.finished()) {
    stop(L"finished");
    run.left = stillToMeasure();
    run.waiting = !run.left.empty();
    situation::notifyText(L"Measured every move: " + run.file.filename().wstring() +
                          (run.waiting ? L". Next: put one of these on P1 and it starts by itself: " + run.left : L". Every plan is measured."));
    return;
  }
  run.settling = true;
  run.settle_frames = run.settled = 0;
}

std::wstring moveprobe::statusLine() {
  if (run.waiting && !run.active) return L"MEASURE waiting: put a character that still needs measuring on P1 (" + run.left + L")   [M cancel]";
  if (!run.active) return L"";
  return L"MEASURE " + widen(run.planner.plan().character) + L"   " + widen(run.planner.status()) + L"   [M stop]";
}
