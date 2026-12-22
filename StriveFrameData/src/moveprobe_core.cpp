// The move measurer's planner and analysis (moveprobe.h). Pure: no game access, so the desk test can drive it with a
// simulated game.
#include "moveprobe.h"
#include "json_lite.h"
#include <algorithm>
#include <format>
#include <set>

namespace moveprobe {

namespace {

// states a motion input passes through before the move itself (they don't count as the move starting)
bool neutralish(const std::string &s) {
  static const std::set<std::string> n = {"CmnActStand", "CmnActCrouch", "CmnActStand2Crouch", "CmnActCrouch2Stand",
                                          "CmnActFWalk", "CmnActBWalk", ""};
  return n.count(s) > 0;
}

int index(Context c) { return static_cast<int>(c); }

constexpr int PROBE_STEP = 4; // the game buffers presses: a step no longer than the buffer + 1 can't miss a window
constexpr int MIN_GAP = 3;    // a follow-up's first input at least this many frames after the move's press
constexpr int PROBE_CAP = 100; // follow-ups aren't tried later than this (frames from the move's press): check by hand

// what a follow-up's action may be: its own, or for an S follow-up either S (the game picks c.S / f.S by distance)
bool expected(const std::string &want, const std::string &got) {
  if (want.empty()) return false;
  if (got == want) return true;
  const bool s_want = want == "NmlAtk5CNear" || want == "NmlAtk5CFar", s_got = got == "NmlAtk5CNear" || got == "NmlAtk5CFar";
  return s_want && s_got;
}

// move frames from the press up to and including raw frame t (frames where the attacker isn't in hitstop)
int moveFrames(const std::vector<ProbeFrame> &f, int press, int t) {
  int n = 0;
  for (int u = press; u <= t && u < static_cast<int>(f.size()); ++u) n += f[u][0].hitstop == 0 ? 1 : 0;
  return n;
}

} // namespace

const char *contextName(Context c) { return c == Context::Hit ? "hit" : c == Context::Block ? "block" : "whiff"; }

Measured analyse(const std::vector<ProbeFrame> &f, int press) {
  Measured m;
  const int n = static_cast<int>(f.size());
  const auto rel = [&](int t) { return t - press + 1; };
  int start = -1;
  for (int t = 1; t < n && start < 0; ++t) {
    if (!neutralish(f[t][0].state)) start = t;
  }
  if (start < 0) {
    m.note = "the move didn't come out";
    return m;
  }
  m.action = f[start][0].state;
  m.start = rel(start);
  int actionable = -1;
  for (int t = start + 1; t < n && actionable < 0; ++t) {
    if (f[t][0].can_act) actionable = t;
  }
  for (int t = start; t < n && (actionable < 0 || t < actionable); ++t) {
    const auto &s = f[t][0].state;
    if (!neutralish(s) && (m.states.empty() || m.states.back() != s)) m.states.push_back(s);
  }
  // active stretches
  int first_active = -1;
  for (int t = start; t < n; ++t) { // a projectile can stay active after the thrower recovers
    if (!f[t][0].active) continue;
    if (first_active < 0) first_active = t;
    if (!m.active_raw.empty() && m.active_raw.back()[1] == rel(t) - 1) m.active_raw.back()[1] = rel(t);
    else m.active_raw.push_back({rel(t), rel(t)});
  }
  // in move frames: a stretch starts on the frame after the move frames before it (the first active frame counts even
  // when hitstop starts on it, as it does on contact) and ends on the last non-hitstop frame in it
  for (const auto &a : m.active_raw) {
    const int t0 = a[0] + press - 1, t1 = a[1] + press - 1;
    const int first = moveFrames(f, press, t0 - 1) + 1;
    m.active.push_back({first, std::max(first, moveFrames(f, press, t1))});
  }
  // contact: the dummy goes into hitstun or blockstun
  int contact = -1;
  for (int t = start; t < n && contact < 0; ++t) {
    if (f[t][1].in_hitstun || f[t][1].in_blockstun) contact = t;
  }
  if (contact >= 0) {
    m.contact_raw = rel(contact);
    // the dummy is free: on block when its blockstun ends (its "can act" flag lags while it holds back near an active
    // attacker: proximity guard); on hit when it can act (the hitstun flag ends before it can)
    const bool blocked = f[contact][1].in_blockstun;
    for (int t = contact + 1; t < n; ++t) {
      if (blocked ? !f[t][1].in_blockstun : (f[t][1].can_act && !f[t][1].in_hitstun)) {
        m.dummy_actionable_raw = rel(t);
        break;
      }
    }
  }
  if (actionable < 0) {
    m.note = "the attacker couldn't act again within the frames watched";
    return m;
  }
  m.actionable_raw = rel(actionable);
  m.startup = first_active >= 0 ? moveFrames(f, press, first_active - 1) + 1 : 0;
  m.total = moveFrames(f, press, actionable - 1);
  // recovery: after the last active frame before the attacker can act (a projectile can stay active past that)
  int last_own = -1;
  for (int t = start; t < actionable; ++t) if (f[t][0].active) last_own = t;
  m.recovery = last_own >= 0 ? m.total - moveFrames(f, press, last_own) : 0;
  if (m.dummy_actionable_raw) {
    m.has_advantage = true;
    m.advantage = m.dummy_actionable_raw - m.actionable_raw;
  }
  m.valid = true;
  return m;
}

void Planner::start(const Plan &plan, const std::vector<std::string> &skip) {
  plan_ = plan;
  results_.assign(plan.moves.size(), {});
  skip_.assign(plan.moves.size(), false);
  for (size_t i = 0; i < plan.moves.size(); ++i) {
    skip_[i] = std::find(skip.begin(), skip.end(), plan.moves[i].name) != skip.end();
  }
  finished_ = false;
  dummy_guards_ = false;
  move_ = 0;
  while (move_ < static_cast<int>(plan_.moves.size()) && skip_[move_]) ++move_;
  ctx_ = 0;
  fol_action_.assign(plan.followups.size(), "");
  cal_ = 0;
  step_ = plan.followups.empty() ? Step::Base : Step::Calibrate;
  plan_next();
}

int Planner::movesDone() const {
  int n = 0;
  for (size_t i = 0; i < results_.size(); ++i) n += (skip_[i] || results_[i].ctx[2].done) ? 1 : 0;
  return n;
}

bool isThrowAction(const std::string &a) {
  const bool common = a.rfind("NmlAtk", 0) == 0 || a.rfind("CmnAct", 0) == 0;
  return common && a.size() >= 5 && a.compare(a.size() - 5, 5, "Throw") == 0;
}

bool Planner::applies(int move, int followup) const {
  const auto &fo = plan_.followups[followup];
  if (followup < static_cast<int>(fol_action_.size()) && fol_action_[followup].empty() && fo.kind != "followup") return false;
  return fo.after.empty() || fo.after == plan_.moves[move].name;
}

Job Planner::base_job(int move, Context c, int guard) const {
  Job j;
  j.move = move;
  j.context = c;
  j.guard = guard;
  j.distance = c == Context::Whiff ? plan_.whiff_distance : plan_.moves[move].distance + extra_distance_;
  j.attacker = plan_.moves[move].frames;
  j.max_frames = 240;
  return j;
}

Job Planner::follow_job(int move, Context c, int followup, int press) const {
  const Measured &base = results_[move].ctx[index(c)];
  Job j = base_job(move, c, c == Context::Block ? (base.guard == "crouching" ? 1 : 4) : 0);
  j.followup = followup;
  j.press = press;
  const auto &b = plan_.followups[followup].frames;
  const int a_press = static_cast<int>(plan_.moves[move].frames.size());
  const int b_press = a_press + press - 1; // absolute frame (frame 1 = first input)
  const int b_first = b_press - static_cast<int>(b.size()) + 1;
  j.attacker.resize(static_cast<size_t>(std::max(b_first - 1, a_press)), 0);
  for (uint16_t x : b) j.attacker.push_back(x);
  j.max_frames = std::min(240, a_press + base.actionable_raw + 20);
  return j;
}

void Planner::plan_next() {
  if (move_ >= static_cast<int>(plan_.moves.size())) {
    finished_ = true;
    return;
  }
  const Context c = static_cast<Context>(ctx_);
  switch (step_) {
  case Step::Calibrate: { // a follow-up alone, far from the dummy
    job_ = Job{};
    job_.move = move_;
    job_.context = Context::Whiff;
    job_.distance = plan_.whiff_distance;
    job_.attacker = plan_.followups[cal_].frames;
    job_.max_frames = 120;
    job_.followup = -2; // calibration
    break;
  }
  case Step::Base: job_ = base_job(move_, c, c == Context::Block ? 4 : 0); break;
  case Step::BaseCrouch: job_ = base_job(move_, c, 1); break;
  case Step::Probe: job_ = follow_job(move_, c, fol_, probe_press_); break;
  case Step::SearchFirst: job_ = follow_job(move_, c, fol_, (lo_ + hi_) / 2); break;
  case Step::SearchLast: job_ = follow_job(move_, c, fol_, (lo_ + hi_ + 1) / 2); break;
  }
}

void Planner::advance_context() {
  results_[move_].ctx[ctx_].done = true;
  if (++ctx_ > 2) {
    ctx_ = 0;
    extra_distance_ = distance_tries_ = 0;
    do {
      ++move_;
    } while (move_ < static_cast<int>(plan_.moves.size()) && skip_[move_]);
  }
  step_ = Step::Base;
  plan_next();
}

int Planner::cancel_start(const std::vector<ProbeFrame> &f, int press) const {
  const auto &base = base_[ctx_];
  const Measured &m = results_[move_].ctx[ctx_];
  const int a_press = static_cast<int>(plan_.moves[move_].frames.size());
  const int b_press = a_press + press - 1;
  const int b_first = b_press - static_cast<int>(plan_.followups[fol_].frames.size()) + 1;
  const int actionable_abs = a_press + m.actionable_raw - 1;
  for (int t = std::max(1, b_first); t < static_cast<int>(f.size()) && t < actionable_abs; ++t) {
    const std::string &was = t < static_cast<int>(base.size()) ? base[t][0].state : std::string("CmnActStand");
    const std::string &now = f[t][0].state;
    if (now != was && !neutralish(now)) {
      // the follow-up itself (a special's follow-up has no action of its own to compare with: any new one counts)
      const bool fo = plan_.followups[fol_].kind == "followup";
      return (fo || expected(fol_action_[fol_], now)) ? t - a_press + 1 : 0;
    }
  }
  return 0;
}

void Planner::result(const std::vector<ProbeFrame> &frames, const ViewerStats &viewer) {
  if (finished_) return;
  MoveResult &r = results_[move_];
  Measured &m = r.ctx[ctx_];
  const Context c = static_cast<Context>(ctx_);
  const int a_press = static_cast<int>(plan_.moves[move_].frames.size());

  if (step_ == Step::Calibrate) {
    const Measured got = analyse(frames, static_cast<int>(plan_.followups[cal_].frames.size()));
    fol_action_[cal_] = got.action;
    if (++cal_ >= static_cast<int>(plan_.followups.size())) step_ = Step::Base;
    plan_next();
    return;
  }

  if (step_ == Step::Base || step_ == Step::BaseCrouch) {
    Measured got = analyse(frames, a_press);
    got.viewer = viewer;
    got.viewer.has_advantage = viewer.valid && got.contact_raw > 0 && c != Context::Whiff;
    bool ok = got.valid;
    // no active frames at all, even far away (Johnny's cards, 236H): nothing the measurer or the frame viewer can
    // count, and trying further away won't change that. Leave the whole move to be checked by hand
    if (ok && got.active.empty()) {
      for (int c2 = 0; c2 < 3; ++c2) {
        Measured &x = r.ctx[c2];
        if (x.done) continue;
        x = Measured{};
        x.action = got.action;
        x.note = "no active frames seen";
        x.manual = "no active frames seen (no hitbox of its own): check by hand";
        x.done = true;
      }
      ctx_ = 2;
      advance_context();
      return;
    }
    // came out as another move (f.S as c.S up close): try again from further away, a few times
    const auto &want = plan_.moves[move_].actions;
    if (ok && !want.empty() && std::find(want.begin(), want.end(), got.action) == want.end()) {
      if (c != Context::Whiff && distance_tries_ < 4) {
        ++distance_tries_;
        extra_distance_ += 100000;
        if (step_ == Step::BaseCrouch) step_ = Step::Base;
        plan_next();
        return;
      }
      ok = false;
      got.note = "came out as " + got.action + (c == Context::Whiff ? " from far away" : std::format(" (tried up to {} apart)", plan_.moves[move_].distance + extra_distance_));
    }
    // a move that comes out as a throw: throws take long to measure, so leave the whole move to be checked by hand
    if (ok && isThrowAction(got.action)) {
      for (int c2 = 0; c2 < 3; ++c2) {
        Measured &x = r.ctx[c2];
        if (x.done) continue;
        x = Measured{};
        x.action = got.action;
        x.note = "came out as a throw (" + got.action + ")";
        x.manual = "came out as a throw: check by hand";
        x.done = true;
      }
      ctx_ = 2;
      advance_context(); // marks it done and goes on to the next move
      return;
    }
    if (ok && c == Context::Hit) {
      if (!got.contact_raw) {
        // out of reach up close (a card thrown in an arc): try again from further away, a few times
        if (distance_tries_ < 4) {
          ++distance_tries_;
          extra_distance_ += 100000;
          plan_next();
          return;
        }
        ok = false;
        got.note = std::format("never connected (tried up to {} apart)", plan_.moves[move_].distance + extra_distance_);
      }
      else if (frames[a_press + got.contact_raw - 1][1].in_blockstun) {
        // the training dummy guards by itself: nothing measured on hit would be right. Stop until it's set to no guard
        dummy_guards_ = true;
        return;
      }
    }
    if (c == Context::Block) {
      const bool blocked = got.valid && got.contact_raw && frames[a_press + got.contact_raw - 1][1].in_blockstun;
      bool hit_after = false;
      for (const auto &x : frames) hit_after |= x[1].in_hitstun;
      if (blocked && !hit_after) {
        // the stance from the dummy's guard animation (a dummy set to crouch blocks crouching whatever it holds)
        const std::string &gs = frames[a_press + got.contact_raw - 1][1].state;
        got.guard = gs.find("Crouch") != std::string::npos ? "crouching" : gs.find("Air") != std::string::npos ? "air" : "standing";
      } else if (step_ == Step::Base) {
        step_ = Step::BaseCrouch; // try the other guard
        plan_next();
        return;
      } else {
        ok = false;
        got.note = got.contact_raw ? "couldn't be blocked standing or crouching" : "never connected (out of range at this distance?)";
      }
    }
    if (ok && c == Context::Whiff && got.contact_raw) { ok = false; got.note = "connects even from far away"; }
    if (ok && c == Context::Whiff && !r.ctx[0].action.empty() && got.action != r.ctx[0].action) {
      ok = false;
      got.note = "came out as " + got.action + " from far away (can't whiff as itself)";
    }
    got.valid = ok;
    got.done = false;
    m = got;
    base_[ctx_] = frames;
    // follow-ups: first try on the frame after contact (whiff: after the first active frame, else after the start)
    fol_ = -1;
    if (ok && plan_.moves[move_].kind != "throw") {
      for (int i = 0; i < static_cast<int>(plan_.followups.size()); ++i) {
        if (applies(move_, i)) { fol_ = i; break; }
      }
    }
    if (fol_ < 0) { advance_context(); return; }
    if (m.actionable_raw - 1 > PROBE_CAP) {
      m.manual = "recovers after frame " + std::to_string(PROBE_CAP) + ": follow-ups weren't tried past it";
    }
    step_ = Step::Probe;
  } else {
    const int press = job_.press;
    const int s = cancel_start(frames, press);
    starts_[press] = s;
    const std::string &name = plan_.followups[fol_].name;
    ++m.tried[name];
    // the window: the earliest press that still cancels (searching down from a success), then the latest
    auto begin_last = [&]() {
      step_ = Step::SearchLast;
      lo_ = probe_press_;                                   // a known success
      hi_ = std::max(probe_press_, std::min(m.actionable_raw - 1, PROBE_CAP));
      return lo_ < hi_;
    };
    // a window that reaches the cap may go on past it: say so
    auto record = [&]() {
      m.cancels[name] = win_;
      if (lo_ >= PROBE_CAP && m.actionable_raw - 1 > PROBE_CAP) {
        m.manual += (m.manual.empty() ? "" : "; ") + name + " window may go on past frame " + std::to_string(PROBE_CAP);
      }
    };
    bool more = false;
    if (step_ == Step::Probe) {
      if (s <= 0 && !probes_.empty()) { // try the next frame along
        last_failed_ = press;
        probe_press_ = probes_.front();
        probes_.erase(probes_.begin());
        plan_next();
        return;
      }
      if (s > 0) {
        probe_press_ = press;
        win_ = Window{};
        const int t = a_press + s - 1;
        win_.action = t < static_cast<int>(frames.size()) ? frames[t][0].state : "";
        // the earliest press: after the last probe that failed (or the first possible press)
        lo_ = std::max(static_cast<int>(plan_.followups[fol_].frames.size()) + MIN_GAP, last_failed_ + 1);
        hi_ = press;                                                      // a known success
        if (lo_ < hi_) { step_ = Step::SearchFirst; more = true; }
        else { found_ = press; win_.first = s; more = begin_last(); }
        if (!more) { win_.last = starts_[lo_]; record(); }
      }
    } else if (step_ == Step::SearchFirst) {
      if (s > 0) hi_ = press; else lo_ = press + 1;
      if (lo_ < hi_) more = true;
      else {
        found_ = lo_;
        win_.first = starts_[lo_];
        more = begin_last();
        if (!more) { win_.last = starts_[lo_]; record(); }
      }
    } else if (step_ == Step::SearchLast) {
      if (s > 0) lo_ = press; else hi_ = press - 1;
      if (lo_ < hi_) more = true;
      else { win_.last = starts_[lo_]; record(); }
    }
    if (more) { plan_next(); return; }
    // next follow-up
    int nf = -1;
    for (int i = fol_ + 1; i < static_cast<int>(plan_.followups.size()); ++i) {
      if (applies(move_, i)) { nf = i; break; }
    }
    if (nf < 0) { advance_context(); return; }
    fol_ = nf;
    step_ = Step::Probe;
  }
  // the presses to try for this follow-up: from just after contact (or the first active frame) every PROBE_STEP
  // frames until the move recovers
  starts_.clear();
  probes_.clear();
  last_failed_ = 0;
  const int L = static_cast<int>(plan_.followups[fol_].frames.size());
  int p = m.contact_raw ? m.contact_raw + 1 : (!m.active_raw.empty() ? m.active_raw[0][0] + 1 : m.start + 1);
  p = std::max(p, L + MIN_GAP);
  for (int q = p; q < m.actionable_raw && q <= PROBE_CAP; q += PROBE_STEP) probes_.push_back(q);
  if (probes_.empty()) probes_.push_back(std::min(PROBE_CAP, std::max(L + MIN_GAP, m.actionable_raw - 1)));
  probe_press_ = probes_.front();
  probes_.erase(probes_.begin());
  plan_next();
}

std::string Planner::status() const {
  if (finished_) return "done";
  const auto &mv = plan_.moves[move_];
  std::string s = std::format("{} on {} ({}/{} moves)", mv.name, contextName(static_cast<Context>(ctx_)), movesDone() + 1,
                              plan_.moves.size());
  if (step_ == Step::Calibrate) return std::format("learning what {} comes out as ({}/{})", plan_.followups[cal_].name, cal_ + 1, plan_.followups.size());
  if (job_.followup >= 0) s += std::format(", then {} at frame {}", plan_.followups[job_.followup].name, job_.press);
  return s;
}

// ---- files

bool parsePlan(const std::string &text, Plan &out, std::string &error) {
  jsonlite::Value v;
  if (!jsonlite::Parser(text).parse(v, error)) return false;
  out = Plan{};
  out.chara = static_cast<int>(v["chara"].asInt(-1));
  out.character = v["character"].asString();
  out.whiff_distance = static_cast<int>(v["whiff_distance"].asInt(1200000));
  auto seqs = [&](const jsonlite::Value &arr, std::vector<InputSeq> &to) {
    for (const auto &x : arr.arr) {
      InputSeq s;
      s.name = x["name"].asString();
      s.kind = x["kind"].asString();
      s.after = x["after"].asString();
      s.distance = static_cast<int>(x["distance"].asInt(120000));
      for (const auto &a : x["actions"].arr) s.actions.push_back(a.str);
      for (const auto &f : x["frames"].arr) s.frames.push_back(static_cast<uint16_t>(f.asInt()));
      if (s.name.empty() || s.frames.empty()) {
        error = "a plan entry needs a name and frames";
        return false;
      }
      to.push_back(std::move(s));
    }
    return true;
  };
  if (!seqs(v["moves"], out.moves) || !seqs(v["followups"], out.followups)) return false;
  if (out.chara < 0 || out.moves.empty()) {
    error = "the plan needs \"chara\" and at least one move";
    return false;
  }
  return true;
}

namespace {
std::string ranges(const std::vector<std::array<int, 2>> &v) {
  std::string s = "[";
  for (size_t i = 0; i < v.size(); ++i) s += std::format("{}[{}, {}]", i ? ", " : "", v[i][0], v[i][1]);
  return s + "]";
}
std::string measuredJson(const Measured &m) {
  std::string s = std::format("{{\"valid\": {}", m.valid ? "true" : "false");
  if (!m.note.empty()) s += ", \"note\": " + jsonlite::quote(m.note);
  if (!m.action.empty()) s += ", \"action\": " + jsonlite::quote(m.action);
  if (!m.states.empty()) {
    s += ", \"states\": [";
    for (size_t i = 0; i < m.states.size(); ++i) s += (i ? ", " : "") + jsonlite::quote(m.states[i]);
    s += "]";
  }
  if (!m.guard.empty()) s += ", \"guard\": " + jsonlite::quote(m.guard);
  if (m.viewer.valid) {
    s += std::format(", \"frame_viewer\": {{\"startup\": {}, \"active\": [", m.viewer.startup);
    for (size_t i = 0; i < m.viewer.active.size(); ++i)
      s += std::format("{}[{}, {}]", i ? ", " : "", m.viewer.active[i][0], m.viewer.active[i][1]);
    s += std::format("], \"recovery\": {}", m.viewer.recovery);
    if (m.viewer.has_advantage) s += std::format(", \"advantage\": {}", m.viewer.advantage);
    s += "}";
  }
  if (!m.manual.empty()) s += ", \"manual\": " + jsonlite::quote(m.manual);
  s += std::format(", \"startup\": {}, \"active\": {}, \"recovery\": {}, \"total\": {}", m.startup, ranges(m.active), m.recovery, m.total);
  if (m.has_advantage) s += std::format(", \"advantage\": {}", m.advantage);
  s += std::format(", \"raw\": {{\"start\": {}, \"active\": {}, \"contact\": {}, \"actionable\": {}, \"dummy_actionable\": {}}}",
                   m.start, ranges(m.active_raw), m.contact_raw, m.actionable_raw, m.dummy_actionable_raw);
  s += ", \"cancels\": {";
  bool first = true;
  for (const auto &[name, w] : m.cancels) {
    s += std::format("{}{}: {{\"first\": {}, \"last\": {}, \"action\": {}}}", first ? "" : ", ", jsonlite::quote(name), w.first,
                     w.last, jsonlite::quote(w.action));
    first = false;
  }
  return s + "}}";
}
} // namespace

std::string toJson(const Plan &plan, const std::vector<MoveResult> &results, const std::string &game_build,
                   const std::map<std::string, std::string> &previous) {
  std::string s = "{\n  \"chara\": " + std::to_string(plan.chara) + ",\n  \"character\": " + jsonlite::quote(plan.character) +
                  ",\n  \"game_build\": " + jsonlite::quote(game_build) + ",\n  \"moves\": {";
  bool first = true;
  for (size_t i = 0; i < plan.moves.size(); ++i) {
    const auto &mv = plan.moves[i];
    std::string entry;
    if (i < results.size() && results[i].ctx[2].done) {
      entry = std::format("{{\"kind\": {}, \"frames\": [", jsonlite::quote(mv.kind));
      for (size_t k = 0; k < mv.frames.size(); ++k) entry += (k ? ", " : "") + std::to_string(mv.frames[k]);
      entry += std::format("], \"distance\": {}", mv.distance);
      for (int c = 0; c < 3; ++c) entry += std::format(", \"{}\": {}", contextName(static_cast<Context>(c)), measuredJson(results[i].ctx[c]));
      entry += "}";
    } else if (previous.count(mv.name)) {
      entry = previous.at(mv.name);
    } else {
      continue;
    }
    s += std::string(first ? "\n" : ",\n") + "    " + jsonlite::quote(mv.name) + ": " + entry;
    first = false;
  }
  return s + "\n  }\n}\n";
}

std::map<std::string, std::string> previousMoves(const std::string &text) {
  std::map<std::string, std::string> out;
  jsonlite::Value v;
  std::string error;
  if (!jsonlite::Parser(text).parse(v, error)) return out;
  for (const auto &[name, m] : v["moves"].obj) out[name] = jsonlite::dump(m);
  return out;
}

} // namespace moveprobe
