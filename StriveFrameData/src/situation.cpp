#include "situation.h"

#include "action_set.h"
#include "event_log.h"
#include "arcsys.h"
#include "json_lite.h"
#include "eddie.h"
#include "grading.h"
#include "training_settings.h"
#include "version.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <sstream>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;
namespace fs = std::filesystem;
using actionset::CameraState;
using actionset::InputHistory;
using actionset::RebuildSpec;
using actionset::SideState;

namespace {

// 4 (17 Dec 2026): neutral situations. Characters are stored as P1 / P2 as recorded, one Eddienput script per character,
//   and either character can be practised; settings for a character as the CPU ("then", mixup names) live with its
//   script, grading conditions with the character you practise as. 3: scripts were opponent / your lead-in / your
//   reference, from one point of view. 2: inputs inline in the JSON. 2 and 3 are converted to 4 when the library opens.
constexpr int SCHEMA = 4;
constexpr int OLDEST_MIGRATABLE = 2;
constexpr int MAX_TAG_FRAMES = 6 * 60;               // a situation runs at most 6 s past the tagged frame
constexpr int CONTEXT_BEFORE = 60;                   // context.csv starts up to 1 s before the start frame
constexpr size_t BUFFER_FRAMES = actionset::MAX_MOVE_BACK + MAX_TAG_FRAMES + CONTEXT_BEFORE + 4;
constexpr int RESET_GRACE = 30;                      // auto-reset this long after the span ends
constexpr int SETTLE_MAX = 120;                      // a rep waits at most this long for both characters to settle
// A button pressed this recently before the start frame may still be waiting in the game's input buffer. The rebuild
// can't restore that wait (found 13 Dec 2026: a 5C pressed during the round-start lock came out 5 frames late), so a
// start frame needs this many press-free frames before it, and the press is replayed as a recorded input instead.
constexpr int PRESS_WINDOW = 6;
constexpr int START_FORWARD = 60; // finishTag: how far after the tag the start may move when nothing before it works
constexpr int MIN_LENGTH = 30;    // ... leaving at least this many frames to play
constexpr uint16_t BUTTON_BITS = 0xFFF0;
constexpr int ROUND_TIMER_FULL = 99 * 60; // asw_state::TimerFrames at the start of a round

// Roster order of chara_id. Confirmed in recordings: Sol 0, Ky 1, Potemkin 5, Johnny 24, Ragna 34. The rest follow
// the game's internal character order; unconfirmed IDs fall back to "Chara<id>". Folder names only: files store the
// ID, and the lookup uses this same table, so a wrong name here is cosmetic.
const char *charaName(int id) {
  static const char *names[] = {
      "Sol", "Ky", "May", "Axl", "Chipp", "Potemkin", "Faust", "Millia", "Zato", "Ramlethal",
      "Leo", "Nagoriyuki", "Giovanna", "Anji", "Ino", "Goldlewis", "Jack-O", "Happy Chaos", "Baiken", "Testament",
      "Bridget", "Sin", "Bedman", "Asuka", "Johnny", "Elphelt", "ABA", "Slayer", "Dizzy", "Venom",
      "Unika", "Lucy"};
  if (id == 34) return "Ragna";
  if (id >= 0 && id < static_cast<int>(sizeof(names) / sizeof(names[0]))) return names[id];
  return nullptr;
}

std::string charaFolder(int id) {
  const char *n = charaName(id);
  return n ? std::string(n) : "Chara" + std::to_string(id);
}

int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// wide to UTF-8 (notices written back for the companion app)
std::string narrow(const std::wstring &w) {
  std::string out;
  for (size_t i = 0; i < w.size(); ++i) {
    unsigned cp = static_cast<unsigned>(w[i]);
    if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && i + 1 < w.size()) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<unsigned>(w[++i]) - 0xDC00);
    }
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
  }
  return out;
}

// UTF-8 to wide (names and notes edited in the companion app can hold any character)
std::wstring widen(const std::string &s) {
  std::wstring out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    unsigned cp = c, extra = 0;
    if (c >= 0xF0) { cp = c & 0x07; extra = 3; }
    else if (c >= 0xE0) { cp = c & 0x0F; extra = 2; }
    else if (c >= 0xC0) { cp = c & 0x1F; extra = 1; }
    else if (c >= 0x80) { out += L'?'; ++i; continue; }
    if (i + extra >= s.size() + (extra ? 0 : 1) && extra) { out += L'?'; break; }
    for (unsigned k = 1; k <= extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += 1 + extra;
    if (cp >= 0x10000 && sizeof(wchar_t) == 2) {
      cp -= 0x10000;
      out += static_cast<wchar_t>(0xD800 + (cp >> 10));
      out += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
    } else {
      out += static_cast<wchar_t>(cp);
    }
  }
  return out;
}

fs::path libraryDir() {
  return fs::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_library";
}

std::string localTime(const char *fmt) {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[40];
  std::strftime(buf, sizeof(buf), fmt, &tm);
  return buf;
}

std::string randomId() {
  static std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%06x", static_cast<unsigned>(rng() & 0xFFFFFF));
  return buf;
}

// ---- RECFLG text form ----
// RECFLG directions are screen-absolute: bit 0 up, bit 1 down, bit 2 screen-left, bit 3 screen-right (checked 13 Dec
// 2026 against walk direction in two recordings; earlier notes had 2 and 3 the wrong way round).
// Inputs are stored facing-relative (as if facing right: bit 3 forward, bit 2 back), run-length encoded as
// [frames, direction, buttons]: direction in numpad notation (5 = neutral), buttons = the other bits in hex.
// A direction no stick can make (up+down, forward+back) is written as "d<hex of bits 0-3>" so nothing is lost.
constexpr uint16_t UP = 1, DOWN = 2, BACK = 4, FWD = 8; // as if facing right

uint16_t mirror(uint16_t f) {
  const uint16_t r = f & FWD, l = f & BACK;
  return static_cast<uint16_t>((f & ~(FWD | BACK)) | (r ? BACK : 0) | (l ? FWD : 0));
}

std::string dirText(uint16_t f) {
  const uint16_t d = f & 0xF;
  static const struct { uint16_t bits; const char *pad; } table[] = {
      {0, "5"}, {UP, "8"}, {DOWN, "2"}, {FWD, "6"}, {BACK, "4"},
      {UP | FWD, "9"}, {UP | BACK, "7"}, {DOWN | FWD, "3"}, {DOWN | BACK, "1"}};
  for (const auto &t : table) {
    if (t.bits == d) return t.pad;
  }
  char buf[8];
  std::snprintf(buf, sizeof(buf), "d%X", d);
  return buf;
}

bool parseDir(const std::string &s, uint16_t &out) {
  static const uint16_t pads[10] = {0, DOWN | BACK, DOWN, DOWN | FWD, BACK, 0, FWD, UP | BACK, UP, UP | FWD};
  if (s.size() == 1 && s[0] >= '1' && s[0] <= '9') {
    out = pads[s[0] - '0'];
    return true;
  }
  if (s.size() == 2 && (s[0] == 'd' || s[0] == 'D')) {
    try {
      out = static_cast<uint16_t>(std::stoul(s.substr(1), nullptr, 16) & 0xF);
      return true;
    } catch (...) {
    }
  }
  return false;
}

std::string hex(unsigned v, int digits) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%0*X", digits, v);
  return buf;
}

// Buttons (checked 13 Dec 2026 against the normals that came out in recordings): P 0x10, K 0x20, S 0x40, H 0x80,
// D 0x100. Written as letters ("S", "PK", "" for none); any other bit makes the whole value hex ("0x0230").
constexpr struct { char letter; uint16_t bit; } BUTTONS[] = {{'P', 0x10}, {'K', 0x20}, {'S', 0x40}, {'H', 0x80}, {'D', 0x100}};
constexpr uint16_t NAMED_BUTTONS = 0x1F0;

std::string buttonText(uint16_t f) {
  const uint16_t b = f & 0xFFF0;
  if (b & ~NAMED_BUTTONS) return hex(b, 4);
  std::string out;
  for (const auto &x : BUTTONS) {
    if (b & x.bit) out += x.letter;
  }
  return out;
}

bool parseButtons(const std::string &s, uint16_t &out) {
  out = 0;
  if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) {
    try {
      out = static_cast<uint16_t>(std::stoul(s, nullptr, 16) & 0xFFF0);
      return true;
    } catch (...) {
      return false;
    }
  }
  for (char c : s) {
    if (c == ' ' || c == '+' || c == '-') continue;
    bool found = false;
    for (const auto &x : BUTTONS) {
      if (std::toupper(static_cast<unsigned char>(c)) == x.letter) {
        out |= x.bit;
        found = true;
      }
    }
    if (!found) return false;
  }
  return true;
}

std::string rleJson(const std::vector<uint16_t> &frames) {
  std::string out = "[";
  size_t i = 0;
  bool first = true;
  while (i < frames.size()) {
    size_t j = i;
    while (j < frames.size() && frames[j] == frames[i]) ++j;
    out += first ? "" : ", ";
    first = false;
    out += std::format("[{}, \"{}\", \"{}\"]", j - i, dirText(frames[i]), buttonText(frames[i]));
    i = j;
  }
  return out + "]";
}

bool parseRle(const jsonlite::Value &v, std::vector<uint16_t> &out, std::string &error) {
  out.clear();
  if (!v.isArray()) {
    error = "inputs are not a list";
    return false;
  }
  for (const auto &run : v.arr) {
    const int64_t n = run.at(0).asInt(-1);
    uint16_t dir = 0;
    if (n < 0 || n > 100000 || !parseDir(run.at(1).asString(), dir)) {
      error = "bad input run";
      return false;
    }
    uint16_t buttons = 0;
    if (!parseButtons(run.at(2).asString(""), buttons)) {
      error = "bad buttons \"" + run.at(2).asString("") + "\" (use letters P K S H D, or hex)";
      return false;
    }
    out.insert(out.end(), static_cast<size_t>(n), static_cast<uint16_t>(dir | buttons));
  }
  return true;
}

std::string historyHex(const InputHistory &h) {
  std::string out;
  out.reserve(h.size() * 2);
  char buf[3];
  for (uint8_t b : h) {
    std::snprintf(buf, sizeof(buf), "%02x", b);
    out += buf;
  }
  return out;
}

bool parseHistory(const std::string &s, InputHistory &out) {
  if (s.size() != out.size() * 2) return false;
  for (size_t i = 0; i < out.size(); ++i) {
    try {
      out[i] = static_cast<uint8_t>(std::stoul(s.substr(i * 2, 2), nullptr, 16));
    } catch (...) {
      return false;
    }
  }
  return true;
}

// ---- side state <-> JSON ----
// Positions and the camera are stored relative to the stage middle (stages sit at different world offsets).

std::string sideJson(const SideState &s, int stage_mid, const char *indent) {
  std::string flags;
  for (size_t i = 0; i < s.flags.size(); ++i) flags += (i ? ", " : "") + jsonlite::quote(hex(s.flags[i], 8));
  // this character's own values (chara_state.h), only for characters that have some
  std::string chara;
  for (const auto &[name, value] : s.chara_values) chara += (chara.empty() ? "" : ", ") + jsonlite::quote(name) + ": " + std::to_string(value);
  if (!chara.empty()) chara = std::format(",\n{}  \"chara\": {{ {} }}", indent, chara);
  return std::format(
      "{{\n{0}  \"state\": {1}, \"action_time\": {2}, \"hitstop\": {21},\n"
      "{0}  \"pos\": [{3}, {4}], \"vel\": [{5}, {6}], \"pushback\": {7}, \"facing\": \"{8}\",\n"
      "{0}  \"hp\": {9}, \"tension\": {10}, \"burst\": {11}, \"risc\": {12},\n"
      "{0}  \"can_act\": {13}, \"in_hitstun\": {14}, \"hitstun\": {15}, \"in_blockstun\": {16}, \"blockstun\": {17},\n"
      "{0}  \"enable_flag\": \"{18}\", \"attack_flag\": \"{19}\", \"flags\": [{20}]{22}\n{0}}}",
      indent, jsonlite::quote(s.state), s.action_time, s.pos_x - stage_mid * 1000, s.pos_y, s.vel_x, s.vel_y, s.pushback,
      s.facing ? "left" : "right", s.hp, s.tension, s.burst, s.risc, s.can_act ? "true" : "false",
      s.in_hitstun ? "true" : "false", s.hitstun, s.in_blockstun ? "true" : "false", s.blockstun, hex(s.enable_flag, 8),
      hex(s.attack_flag, 8), flags, s.hitstop, chara);
}

unsigned hexValue(const jsonlite::Value &v) {
  try {
    return static_cast<unsigned>(std::stoul(v.asString("0"), nullptr, 0));
  } catch (...) {
    return 0;
  }
}

bool parseSide(const jsonlite::Value &v, int chara, SideState &s, std::string &error) {
  if (!v.isObject() || v["state"].asString().empty()) {
    error = "start state is missing";
    return false;
  }
  s.chara = chara;
  s.state = v["state"].asString();
  s.action_time = static_cast<int>(v["action_time"].asInt(1));
  s.has_hitstop = v["hitstop"].isNumber(); // situations saved before 19 Dec 2026: worked out from context.csv (loadFile)
  s.hitstop = static_cast<int>(v["hitstop"].asInt());
  s.pos_x = static_cast<int>(v["pos"].at(0).asInt());
  s.pos_y = static_cast<int>(v["pos"].at(1).asInt());
  s.vel_x = static_cast<int>(v["vel"].at(0).asInt());
  s.vel_y = static_cast<int>(v["vel"].at(1).asInt());
  s.has_pushback = true;
  s.pushback = static_cast<int>(v["pushback"].asInt());
  s.facing = v["facing"].asString("right") == "left" ? 1 : 0;
  s.hp = static_cast<int>(v["hp"].asInt(420));
  s.tension = static_cast<int>(v["tension"].asInt());
  s.burst = static_cast<int>(v["burst"].asInt());
  s.risc = static_cast<int>(v["risc"].asInt());
  s.can_act = v["can_act"].asBool();
  s.in_hitstun = v["in_hitstun"].asBool();
  s.hitstun = static_cast<int>(v["hitstun"].asInt());
  s.in_blockstun = v["in_blockstun"].asBool();
  s.blockstun = static_cast<int>(v["blockstun"].asInt());
  s.has_enable = v["enable_flag"].isString();
  s.enable_flag = hexValue(v["enable_flag"]);
  s.attack_flag = hexValue(v["attack_flag"]);
  s.has_flags = v["flags"].size() == s.flags.size();
  for (size_t i = 0; s.has_flags && i < s.flags.size(); ++i) s.flags[i] = hexValue(v["flags"].at(i));
  for (const auto &[name, value] : v["chara"].obj) s.chara_values[name] = static_cast<int>(value.asInt());
  return true;
}

// ---- capture buffer ----

struct Frame {
  int frame = 0;
  int round = 0;
  int timer = 0; // round timer in frames (asw_state); frozen during the round-start lock
  std::array<SideState, 2> side;
  CameraState camera;
  std::array<InputHistory, 2> history;
};

std::deque<Frame> buffer;
int you_side = 0;
bool you_side_chosen = false; // Y pressed in this battle: don't move you to the remembered character's side

struct Tag {
  bool active = false;
  int frame = 0;      // T: the situation starts here (moved back if needed, see finishTag)
  int takeover = -1;  // I: you take control here (-1: at the start)
  bool replay = false;
} tag;

std::wstring pending_notice;
void *battle_state = nullptr; // the battle game state object, from afterFrame (training_settings.h reads through it)

void notice(std::wstring text) { pending_notice = std::move(text); }

void capture(asw_engine *engine) {
  const int frame = engine->GameFrame;
  const auto *state = asw_state::get();
  const int round = state ? state->RoundCount : 0;
  if (!buffer.empty()) {
    if (frame == buffer.back().frame) return; // paused or skipped update
    if (round != buffer.back().round) buffer.clear();
    // replay seek or rewind: drop everything from this frame on (it is being simulated again)
    while (!buffer.empty() && buffer.back().frame >= frame) buffer.pop_back();
  }
  Frame f;
  f.frame = frame;
  f.round = round;
  f.timer = state ? state->TimerFrames : 0;
  for (int s = 0; s < 2; ++s) {
    f.side[s] = actionset::readSide(engine, s);
    f.history[s] = actionset::readHistory(engine, s);
  }
  f.camera = actionset::readCamera();
  buffer.push_back(std::move(f));
  while (buffer.size() > BUFFER_FRAMES) buffer.pop_front();
}

std::wstring finishTag();

// ---- training session ----

// A situation loaded from one side: "you" is the character you practise as (slot you_slot in the recording), the other
// is the CPU. Everything below is already turned to that point of view.
struct Loaded {
  fs::path folder;
  std::string id, name, created, option_name = "As played";
  int you_slot = 0;                    // 0 = you were P1 in the recording, 1 = P2
  std::string variant;                 // "" = the recording; else the id of an entry in "variants"
  std::array<std::string, 2> files;    // the two scripts, by recorded slot
  int you_chara = -1, opp_chara = -1;
  int lead_in = 0;    // frames played from the start frame to the tagged frame
  bool takeover = true; // false: nobody takes over, both characters play their scripts (start.takeover / a variant's)
  int source_stage_mid = 0; // the recorded stage's middle (source.stage_mid): positions are saved relative to it
  int length = 0;     // frames after the tagged frame
  bool auto_reset = true;
  bool build_mismatch = false;
  RebuildSpec spec;
  // drift check: the recorded state per frame (context.csv, offset 0 = start frame; [0] = you, [1] = opponent), and the
  // first input frame that differs from the recording (edited option or trimmed script)
  struct Pose {
    std::string state;
    int action_time = 0, pos_x = 0, pos_y = 0;
    bool operator==(const Pose &) const = default;
  };
  std::vector<std::array<Pose, 2>> context;
  fs::file_time_type mtime{}; // newest of situation.json and its scripts (F9 reloads when it changes)
  // inputs: your lead-in and reference (fixed), the opponent's script (Eddienput, may hold mixups: chosen per rep)
  std::vector<uint16_t> lead, reference;
  bool opp_scripted = false;
  eddie::Script opp_script;
  std::vector<uint16_t> opp_fixed;   // schema 2: inputs inline in the JSON
  uint16_t then_input = 0;
  bool then_dummy = false;
  std::vector<uint16_t> rec_you, rec_opp; // as recorded (for finding where edits start)
  // drill grading (grading.h): the "success" conditions for practising as you, and names for the CPU script's mixup options
  std::vector<grading::Condition> success;
  std::vector<std::vector<std::string>> mixup_names;
};

// context.csv rows with offset >= 0, indexed by offset ("" when the file is missing: no drift check). Columns are p1_ /
// p2_; row[0] is you (slot you_slot), row[1] the CPU.
void loadContext(const fs::path &path, std::vector<std::array<Loaded::Pose, 2>> &out, int you_slot) {
  out.clear();
  std::ifstream f(path);
  std::string line;
  if (!f || !std::getline(f, line)) return;
  auto split = [](const std::string &l) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : l) {
      if (c == ',') {
        v.push_back(cur);
        cur.clear();
      } else if (c != '\r') cur += c;
    }
    v.push_back(cur);
    return v;
  };
  const auto header = split(line);
  auto col = [&](const char *name) {
    for (size_t i = 0; i < header.size(); ++i) {
      if (header[i] == name) return static_cast<int>(i);
    }
    return -1;
  };
  const int c_off = col("offset");
  const std::string y = you_slot ? "p2_" : "p1_", o = you_slot ? "p1_" : "p2_";
  const int c[2][4] = {{col((y + "state").c_str()), col((y + "action_time").c_str()), col((y + "pos_x").c_str()), col((y + "pos_y").c_str())},
                       {col((o + "state").c_str()), col((o + "action_time").c_str()), col((o + "pos_x").c_str()), col((o + "pos_y").c_str())}};
  if (c_off < 0) return;
  for (const auto &cc : c) {
    for (int x : cc) {
      if (x < 0) return;
    }
  }
  while (std::getline(f, line)) {
    const auto v = split(line);
    if (v.size() < header.size()) continue;
    int offset = 0;
    try {
      offset = std::stoi(v[c_off]);
    } catch (...) {
      continue;
    }
    if (offset < 0) continue;
    if (static_cast<size_t>(offset) != out.size()) break; // gaps: stop here
    std::array<Loaded::Pose, 2> row;
    for (int s = 0; s < 2; ++s) {
      try {
        row[s] = {v[c[s][0]], std::stoi(v[c[s][1]]), std::stoi(v[c[s][2]]), std::stoi(v[c[s][3]])};
      } catch (...) {
        return;
      }
    }
    out.push_back(row);
  }
}

struct Session {
  bool active = false;
  bool stopped = false; // H: playback stopped, the situation stays loaded (F9 plays it again, H again closes it)
  int64_t loaded_at = 0; // unix time the files were last (re)loaded, for the app's "loaded in the game"
  Loaded sit;
  int reps = 0;
  // drift check for the current rep
  bool checking = false;  // still comparing with context.csv
  int edit_from = INT_MAX; // first input frame that differs from the recording this rep
  std::vector<int> chosen; // mixup options picked this rep (the CPU's script)
  std::vector<int> part_starts; // input frame each part of the CPU's script started on this rep (-1 skipped)
  int horizon = -1;        // last rep frame a grading window can close on (-1 none)
  std::wstring last_grade; // the previous rep's grade, for the notice
  int drift_frame = -1;   // first frame that didn't match while it should have
  std::wstring drift_text;
  // drift dump: every frame of this rep and the previous one with everything the mod reads, written to
  // StriveFrameViewer_library/debug when a rep drifts (writeDriftDump)
  struct TraceRow {
    int frame = 0;
    std::array<SideState, 2> side; // [0] you, [1] the opponent
    CameraState camera;
    std::array<uint32_t, 2> history{}; // hash of each side's input buffers
    int shift = 0;                     // actionset::positionShift() for this rep
  };
  std::vector<TraceRow> trace, prev_trace;
  std::string trace_id;        // situation and variant the traces belong to
  int prev_drift = -2;         // the previous rep's drift frame (-1 clean, -2 no previous rep)
  int dumps = 0;               // drift dumps written since the situation was loaded (at most 3)
  std::array<std::vector<uint8_t>, 2> snap, prev_snap; // memory as rebuilt ([0] you, [1] the opponent), for the dump
  // a rep is due but waits for both characters to settle (actionset::settled): afterFrame starts it when they have
  bool settling = false;
  // the dummy's counterattack settings from before this situation turned them off (put back on H, training_settings.h)
  std::optional<trainingsettings::Counters> counters;
  bool dummy_guard = false; // the dummy's Guard setting looked on at the last rep start (statusLine warns)
  int settle_frames = 0;
} session;

// Library overlay: one matchup folder, read when opened (so 100+ situations elsewhere cost nothing)
struct Entry {
  fs::path folder;
  std::string variant; // "" = the recording
  std::string name, created;
  int lead_in = 0, length = 0;
  std::string error; // why it can't be loaded ("" if fine)
  int variants = 0;  // the original: how many variants it has (Enter shows them to pick from)
};
struct Library {
  bool open = false;
  int you = -1, opp = -1;
  std::vector<Entry> all;                // every situation for the matchup
  struct View {
    std::string name;                    // "All" or a deck's name
    std::vector<size_t> items;           // indices into all, in the deck's order
  };
  std::vector<View> views;               // All, then each deck holding at least one of these situations
  int view = 0;
  std::vector<Entry> entries;            // the current view
  int cursor = 0;
  // picking a version: Enter on a situation with variants lists the original and its variants (Left goes back)
  bool picking = false;
  std::string picking_name;
  int picking_from = 0;                  // the cursor to go back to
} library;

// Decks (Phase 7): StriveFrameViewer_library/decks/<name>.json = {"name": "...", "situations": ["You/Opp/folder", ...]},
// written by the companion app. In game only the situations for the loaded matchup are shown.
void loadDecks() {
  std::error_code ec;
  std::vector<std::pair<std::string, std::vector<std::string>>> decks;
  for (const auto &entry : fs::directory_iterator(libraryDir() / "decks", ec)) {
    if (entry.path().extension() != ".json") continue;
    std::ifstream f(entry.path(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    jsonlite::Value v;
    std::string error;
    if (!jsonlite::Parser(ss.str()).parse(v, error)) continue;
    std::vector<std::string> items;
    for (const auto &x : v["situations"].arr) items.push_back(x.asString());
    decks.emplace_back(v["name"].asString(entry.path().stem().string()), std::move(items));
  }
  std::sort(decks.begin(), decks.end());
  const fs::path base = libraryDir() / "situations";
  for (const auto &[name, items] : decks) {
    Library::View view{name, {}};
    for (const auto &rel : items) {
      for (size_t i = 0; i < library.all.size(); ++i) {
        // a deck names a situation ("P1/P2/folder", the recording) or one of its variants ("P1/P2/folder#id")
        const std::string here = library.all[i].folder.lexically_relative(base).generic_string() +
                                 (library.all[i].variant.empty() ? "" : "#" + library.all[i].variant);
        if (here == rel) view.items.push_back(i);
      }
    }
    if (!view.items.empty()) library.views.push_back(std::move(view));
  }
}

std::string last_view = "All"; // the panel reopens on the deck used last

void showView(int view) {
  library.view = view;
  last_view = library.views[view].name;
  library.picking = false;
  library.entries.clear();
  // All lists each situation once (its variants are picked after Enter); a deck lists what it holds
  for (size_t i : library.views[view].items) {
    if (view == 0 && !library.all[i].variant.empty()) continue;
    library.entries.push_back(library.all[i]);
  }
  library.cursor = 0;
  for (size_t i = 0; i < library.entries.size(); ++i) {
    if (session.active && library.entries[i].folder == session.sit.folder &&
        (library.entries[i].variant == session.sit.variant || library.entries[i].variants > 0))
      library.cursor = static_cast<int>(i);
  }
}

// which option each mixup picked last rep, for the optional reveal (V)
bool reveal = false;
std::wstring revealText() {
  if (!session.active || !session.sit.opp_scripted) return L"";
  std::wstring out;
  const auto &parts = session.sit.opp_script.parts;
  int mix = 0;
  for (size_t i = 0; i < parts.size() && i < session.chosen.size(); ++i) {
    if (parts[i].size() < 2) continue;
    ++mix;
    const int c = session.chosen[i];
    out += std::format(L"{}mixup {}: {}", out.empty() ? L"" : L", ", mix,
                       c < 0 ? std::wstring(L"skipped") : std::format(L"option {} of {}", c + 1, parts[i].size()));
  }
  return out.empty() ? L"" : L"Last rep " + out;
}
// the notice after a rep: its grade, then the reveal (V)
std::wstring repSummary() {
  std::wstring out = session.last_grade;
  if (reveal) {
    const std::wstring r = revealText();
    if (!r.empty()) out += (out.empty() ? L"" : L"   ") + r;
  }
  return out;
}
constexpr int LIBRARY_ROWS = 10;
bool reset_due = false; // auto-reset: set after a frame, done at the start of the next tick (where K rebuilds too)

std::wstring folderLabel(int you, int opp) { return widen(charaFolder(you) + " vs " + charaFolder(opp)); }

const char *const SITUATION_KEY_ORDER[] = {"schema", "id", "name", "notes", "tags", "created", "game_build", "mod_version",
                                           "characters", "length_frames", "start", "source", "reset", "scripts", "practise",
                                           "as_recorded_note", "as_recorded"};

// situation.json with its usual key order, one top-level key per line (anything unknown after, sorted)
std::string writeSituationJson(const jsonlite::Value &root) {
  std::string out = "{\n";
  std::vector<std::string> keys;
  for (const char *k : SITUATION_KEY_ORDER) {
    if (root.obj.count(k)) keys.push_back(k);
  }
  for (const auto &[k, v] : root.obj) {
    if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
  }
  for (size_t i = 0; i < keys.size(); ++i) {
    out += "  " + jsonlite::quote(keys[i]) + ": " + jsonlite::dump(root[keys[i]]) + (i + 1 < keys.size() ? ",\n" : "\n");
  }
  return out + "}\n";
}

bool writeText(const fs::path &path, const std::string &text) {
  const fs::path tmp = path.string() + ".tmp";
  {
    std::ofstream f(tmp, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!f) return false;
    f << text;
    if (!f) return false;
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  return !ec;
}

std::string readText(const fs::path &path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

const char *slotKey(int slot) { return slot ? "p2" : "p1"; }

// a character's script file: p1_Elphelt.txt (the slot keeps mirror matches apart)
std::string scriptFile(int slot, int chara) { return std::format("p{}_{}.txt", slot + 1, charaFolder(chara)); }

// "Elphelt vs Johnny - round 2, 0:43" (replays: round and clock time at the takeover) or "- training 23:41"
std::string neutralName(int p1, int p2, bool replay, int round, int timer, const std::string &clock) {
  if (replay) {
    const int elapsed = std::max(0, ROUND_TIMER_FULL - timer) / 60;
    return std::format("{} vs {} - round {}, {}:{:02}", charaFolder(p1), charaFolder(p2), round, elapsed / 60, elapsed % 60);
  }
  return std::format("{} vs {} - training {}", charaFolder(p1), charaFolder(p2), clock);
}

// the comments at the top of a character's script
std::vector<std::string> scriptComments(int slot, int chara, int p1, int p2, int round, int lead_in, size_t frames) {
  const std::string who = charaFolder(chara);
  return {std::format("{} (P{}), {} vs {}, round {}: from the situation's start frame, {} frames.", who, slot + 1, charaFolder(p1),
                      charaFolder(p2), round, frames),
          std::format("Practising as {}: the first {} frames are played for you, then you take over (the rest is what was", who, lead_in),
          "done in the original, kept for comparison).",
          std::format("{} as the CPU: all of it plays, then \"then\" (situation.json, scripts) decides what follows:", who),
          "idle, block, crouch_block or dummy. Edit freely: startmix / option <weight> / endmix picks a random option per rep.",
          "Directions are relative to this character's facing (6 = forward), like Eddienput's P1 side."};
}

struct Header {
  int schema = -1;
  std::array<int, 2> chara = {-1, -1}; // P1, P2 (schema 4)
};

bool readHeader(const fs::path &folder, Header &h, std::string &error) {
  jsonlite::Value root;
  if (!jsonlite::Parser(readText(folder / "situation.json")).parse(root, error)) return false;
  h.schema = static_cast<int>(root["schema"].asInt(-1));
  h.chara = {static_cast<int>(root["characters"]["p1"].asInt(-1)), static_cast<int>(root["characters"]["p2"].asInt(-1))};
  return true;
}

// which recorded slot you play when your character is `you` and the CPU's `opp`; in a mirror match, the side you're on
int slotFor(const std::array<int, 2> &chara, int you, int opp, int side) {
  if (chara[0] == chara[1]) return (you == chara[0] && opp == chara[0]) ? side : -1;
  if (chara[0] == you && chara[1] == opp) return 0;
  if (chara[1] == you && chara[0] == opp) return 1;
  return -1;
}

// the variants of a situation, in order: (id, name). Each variant (made in the app) can override the scripts, the CPU
// settings, the grading conditions, the takeover frame and the length; the top level is the recording.
std::vector<std::pair<std::string, std::string>> variantList(const jsonlite::Value &root) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto &v : root["variants"].arr) {
    const std::string id = v["id"].asString();
    if (!id.empty()) out.emplace_back(id, v["name"].asString(id));
  }
  return out;
}

bool loadFile(const fs::path &folder, Loaded &out, std::string &error, int you_slot, const std::string &variant = "") {
  jsonlite::Value root;
  const std::string text = readText(folder / "situation.json");
  if (text.empty()) {
    error = "situation.json missing";
    return false;
  }
  if (!jsonlite::Parser(text).parse(root, error)) return false;
  const int schema = static_cast<int>(root["schema"].asInt(-1));
  if (schema != SCHEMA) {
    error = schema >= OLDEST_MIGRATABLE && schema < SCHEMA ? "old format (opening the library converts it)"
                                                           : "schema " + std::to_string(schema) + " not supported (this build reads " +
                                                                 std::to_string(SCHEMA) + ")";
    return false;
  }
  const int you = you_slot, opp = 1 - you_slot;
  const char *yk = slotKey(you), *ok = slotKey(opp);
  // a variant's own values win over the recording's
  const jsonlite::Value *var = nullptr;
  for (const auto &v : root["variants"].arr) {
    if (!variant.empty() && v["id"].asString() == variant) var = &v;
  }
  if (!variant.empty() && !var) {
    error = "no variant " + variant;
    return false;
  }
  const auto &scripts_json = var && (*var)["scripts"].isObject() ? (*var)["scripts"] : root["scripts"];
  const auto &practise_json = var && (*var)["practise"].isObject() ? (*var)["practise"] : root["practise"];
  out = Loaded{};
  out.folder = folder;
  out.you_slot = you;
  out.variant = variant;
  out.id = root["id"].asString();
  out.name = root["name"].asString(folder.filename().string());
  if (var) out.name += " - " + (*var)["name"].asString(variant);
  out.created = root["created"].asString();
  out.you_chara = static_cast<int>(root["characters"][yk].asInt(-1));
  out.opp_chara = static_cast<int>(root["characters"][ok].asInt(-1));
  out.build_mismatch = root["game_build"].asString() != GAME_BUILD;
  const auto &start = root["start"];
  out.lead_in = static_cast<int>(start["frames_before_tag"].asInt(-1));
  out.length = static_cast<int>(root["length_frames"].asInt(-1));
  if (var && (*var)["frames_before_tag"].isNumber()) out.lead_in = static_cast<int>((*var)["frames_before_tag"].asInt());
  if (var && (*var)["length_frames"].isNumber()) out.length = static_cast<int>((*var)["length_frames"].asInt());
  out.takeover = start["takeover"].asBool(true);
  if (var && (*var)["takeover"].isBool()) out.takeover = (*var)["takeover"].asBool();
  out.auto_reset = root["reset"]["mode"].asString("auto") == "auto";
  if (out.lead_in < 0 || out.length < 0) {
    error = "frames_before_tag / length_frames missing";
    return false;
  }

  auto &spec = out.spec;
  if (!parseSide(start[yk], out.you_chara, spec.side[0], error)) return false;
  if (!parseSide(start[ok], out.opp_chara, spec.side[1], error)) return false;
  // stored relative to the stage middle: the rebuild shifts from stage middle 0 onto the current stage
  const auto &cam = start["camera"];
  spec.camera.stage_recorded = true;
  spec.camera.stage_mid = 0;
  out.source_stage_mid = static_cast<int>(root["source"]["stage_mid"].asInt(0));
  spec.camera.recorded = cam.isObject();
  spec.camera.center = static_cast<int>(cam["center"].asInt());
  spec.camera.left = static_cast<int>(cam["left"].asInt());
  spec.camera.right = static_cast<int>(cam["right"].asInt());
  spec.has_history = parseHistory(start["input_history"][yk].asString(), spec.history[0]) &&
                     parseHistory(start["input_history"][ok].asString(), spec.history[1]);

  // the CPU's settings live with its script: what it does once the script runs out (idle, block / crouch_block = hold
  // back / down-back facing-relative, dummy = the training dummy's own behaviour), and names for its mixup options
  const auto &cpu = scripts_json[ok];
  const std::string then = cpu["then"].asString("idle");
  if (then == "idle") out.then_input = 0;
  else if (then == "block") out.then_input = BACK;
  else if (then == "crouch_block") out.then_input = DOWN | BACK;
  else if (then == "dummy") out.then_dummy = true;
  else {
    error = "\"then\" must be idle, block, crouch_block or dummy (is \"" + then + "\")";
    return false;
  }
  for (const auto &m : cpu["mixup_names"].arr) {
    std::vector<std::string> names;
    for (const auto &n : m.arr) names.push_back(n.asString());
    out.mixup_names.push_back(std::move(names));
  }

  std::error_code ec;
  out.mtime = fs::last_write_time(folder / "situation.json", ec);
  std::array<eddie::Script, 2> scripts;
  for (int k = 0; k < 2; ++k) {
    const std::string file = scripts_json[slotKey(k)]["file"].asString();
    out.files[k] = file;
    std::ifstream f(folder / file, std::ios::binary);
    if (file.empty() || !f) {
      error = "missing " + (file.empty() ? std::string("script file name") : file);
      return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string e;
    if (!eddie::parse(ss.str(), scripts[k], e)) {
      error = file + ": " + e;
      return false;
    }
    std::error_code ec2;
    out.mtime = std::max(out.mtime, fs::last_write_time(folder / file, ec2));
  }
  out.opp_script = std::move(scripts[opp]);
  out.opp_scripted = true;
  out.option_name = out.files[opp];
  // your own script: its first frames_before_tag frames are your lead-in, the rest the reference (an Eddienput part ends
  // with one extra release frame, so the lead-in is cut to length)
  const std::vector<uint16_t> yours = eddie::playFirst(scripts[you]);
  out.lead.assign(yours.begin(), yours.begin() + std::min(yours.size(), static_cast<size_t>(out.lead_in)));
  out.lead.resize(static_cast<size_t>(out.lead_in), 0);
  if (yours.size() > static_cast<size_t>(out.lead_in)) out.reference.assign(yours.begin() + out.lead_in, yours.end());

  // the original inputs, for finding where an edit starts (files without them count as unedited)
  const auto &recorded = root["as_recorded"];
  if (recorded.isObject()) {
    if (!parseRle(recorded[yk], out.rec_you, error) || !parseRle(recorded[ok], out.rec_opp, error)) {
      out.rec_you.clear();
      out.rec_opp.clear();
    }
    error.clear();
  }
  // drill grading: the conditions for practising as this character
  if (!grading::parse(practise_json[yk]["success"], out.mixup_names, out.success, error)) return false;

  loadContext(folder / "context.csv", out.context, you);
  // saved before hitstop was: work it out from the recording. A frame with hitstop h is followed by h - 1 frames with
  // the same state and action time (checked in F10 recordings, 19 Dec 2026: 16 then 15 frozen frames)
  for (int k = 0; k < 2; ++k) {
    SideState &side = spec.side[k];
    if (side.has_hitstop) continue;
    int frozen = 0;
    while (frozen + 1 < static_cast<int>(out.context.size()) && out.context[frozen + 1][k].state == side.state &&
           out.context[frozen + 1][k].action_time == side.action_time)
      ++frozen;
    side.hitstop = frozen > 0 ? frozen + 1 : 0;
    side.has_hitstop = true;
  }
  spec.inputs_relative = true;
  spec.label = widen(out.name);
  return true;
}

// ---- converting schema 2 and 3 situations ------------------------------------------------------------------------
//
// Up to 17 Dec 2026 a situation was saved from one character's point of view: opponent.txt, you_lead_in.txt,
// you_reference.txt and situations/<you>/<opponent>/. Converting keeps everything: the opponent's script as it is (edits
// included) becomes that character's script with its "then" and mixup names, your lead-in and reference join into your
// character's script, the grading conditions become the ones for practising as your character, context.csv's columns
// are renamed p1_ / p2_, and the folder moves to situations/<P1>/<P2>/ (decks and reps.jsonl follow). An automatic name
// becomes a neutral one.

// point every mention of a moved situation at its new path; old reps also learn which side was played
void followMove(const std::string &old_rel, const std::string &new_rel, int you_slot) {
  std::error_code ec;
  if (old_rel != new_rel) {
    for (const auto &entry : fs::directory_iterator(libraryDir() / "decks", ec)) {
      if (entry.path().extension() != ".json") continue;
      jsonlite::Value deck;
      std::string e;
      if (!jsonlite::Parser(readText(entry.path())).parse(deck, e) || !deck.isObject()) continue;
      bool changed = false;
      for (auto &item : deck.obj["situations"].arr) {
        if (item.asString() == old_rel) {
          item = jsonlite::string(new_rel);
          changed = true;
        }
      }
      if (changed) writeText(entry.path(), jsonlite::dump(deck) + "\n");
    }
  }
  const fs::path reps = libraryDir() / "reps.jsonl";
  const std::string text = readText(reps);
  if (text.empty()) return;
  const std::string from = "\"path\": " + jsonlite::quote(old_rel);
  const std::string to = "\"path\": " + jsonlite::quote(new_rel) + ", \"as\": \"" + slotKey(you_slot) + "\"";
  std::string out;
  bool changed = false;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    const size_t at = line.find(from);
    if (at != std::string::npos && line.find("\"as\": ") == std::string::npos) {
      line.replace(at, from.size(), to);
      changed = true;
    }
    out += line + "\n";
  }
  if (changed) writeText(reps, out);
}

bool migrateFolder(const fs::path &folder, fs::path &now, std::string &error) {
  now = folder;
  jsonlite::Value root;
  if (!jsonlite::Parser(readText(folder / "situation.json")).parse(root, error)) return false;
  const int schema = static_cast<int>(root["schema"].asInt(-1));
  if (schema == SCHEMA) return true;
  if (schema < OLDEST_MIGRATABLE || schema > SCHEMA) {
    error = "schema " + std::to_string(schema) + " is too old to convert: tag it again";
    return false;
  }
  const int you = root["captured_slot"]["you"].asString("p1") == "p2" ? 1 : 0, opp = 1 - you;
  const char *yk = slotKey(you), *ok = slotKey(opp);
  std::array<int, 2> chara{};
  chara[you] = static_cast<int>(root["characters"]["you"].asInt(-1));
  chara[opp] = static_cast<int>(root["characters"]["opponent"].asInt(-1));
  const int lead_in = static_cast<int>(root["start"]["frames_before_tag"].asInt(-1));
  const int length = static_cast<int>(root["length_frames"].asInt(-1));
  const int round = static_cast<int>(root["source"]["round"].asInt(0));
  if (chara[0] < 0 || chara[1] < 0 || lead_in < 0 || length < 0) {
    error = "characters or lengths missing";
    return false;
  }

  // the two scripts
  std::string opp_text, then;
  std::vector<uint16_t> lead, reference;
  if (schema == 3) {
    const std::string opp_file = root["opponent"]["script"].asString("opponent.txt");
    opp_text = readText(folder / opp_file);
    eddie::Script ls, rs, os;
    std::string e;
    if (opp_text.empty() || !eddie::parse(opp_text, os, e)) {
      error = opp_file + (opp_text.empty() ? std::string(" missing") : ": " + e);
      return false;
    }
    if (!eddie::parse(readText(folder / root["you"]["lead_in"].asString("you_lead_in.txt")), ls, e) ||
        !eddie::parse(readText(folder / root["you"]["reference"].asString("you_reference.txt")), rs, e)) {
      error = "your lead-in or reference script: " + e;
      return false;
    }
    lead = eddie::playFirst(ls);
    reference = eddie::playFirst(rs);
    then = root["opponent"]["then"].asString("idle");
  } else {
    const auto &option = root["opponent"]["options"].at(0);
    std::vector<uint16_t> opp_frames;
    if (!parseRle(option["inputs"], opp_frames, error) || !parseRle(root["you"]["lead_in"], lead, error) ||
        !parseRle(root["you"]["reference"], reference, error))
      return false;
    opp_text = eddie::write(opp_frames, scriptComments(opp, chara[opp], chara[0], chara[1], round, lead_in, opp_frames.size()));
    then = option["then"].asString("idle");
  }
  lead.resize(static_cast<size_t>(lead_in), 0);
  reference.resize(static_cast<size_t>(length), 0);
  std::vector<uint16_t> you_frames = lead;
  you_frames.insert(you_frames.end(), reference.begin(), reference.end());
  const std::string you_text = eddie::write(you_frames, scriptComments(you, chara[you], chara[0], chara[1], round, lead_in, you_frames.size()));

  // context.csv: you_ / opp_ columns become p1_ / p2_; the clock at the takeover names the situation
  std::string context_out;
  int timer_at_takeover = ROUND_TIMER_FULL;
  {
    std::istringstream in(readText(folder / "context.csv"));
    std::string line;
    size_t offset_col = SIZE_MAX, timer_col = SIZE_MAX;
    bool header = true;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty()) continue;
      std::vector<std::string> cells;
      std::stringstream ls(line);
      std::string cell;
      while (std::getline(ls, cell, ',')) cells.push_back(cell);
      if (header) {
        for (size_t i = 0; i < cells.size(); ++i) {
          if (cells[i] == "offset") offset_col = i;
          if (cells[i] == "timer") timer_col = i;
          if (cells[i].rfind("you_", 0) == 0) cells[i] = std::string(yk) + "_" + cells[i].substr(4);
          else if (cells[i].rfind("opp_", 0) == 0) cells[i] = std::string(ok) + "_" + cells[i].substr(4);
        }
        header = false;
      } else if (offset_col < cells.size() && timer_col < cells.size() && cells[offset_col] == std::to_string(lead_in)) {
        try {
          timer_at_takeover = std::stoi(cells[timer_col]);
        } catch (...) {
        }
      }
      for (size_t i = 0; i < cells.size(); ++i) context_out += (i ? "," : "") + cells[i];
      context_out += "\n";
    }
  }

  // situation.json
  jsonlite::Value out;
  out.type = jsonlite::Value::Type::Object;
  auto num = [](int64_t v) {
    jsonlite::Value n;
    n.type = jsonlite::Value::Type::Number;
    n.integer = v;
    n.num = static_cast<double>(v);
    return n;
  };
  auto obj = []() {
    jsonlite::Value o;
    o.type = jsonlite::Value::Type::Object;
    return o;
  };
  for (const char *k : {"id", "notes", "tags", "created", "game_build", "mod_version", "length_frames", "source", "reset"}) {
    if (root[k].type != jsonlite::Value::Type::Null) out.obj[k] = root[k];
  }
  out.obj["schema"] = num(SCHEMA);
  // an automatic name ("<you> vs <opponent> - <state> (round N)") becomes a neutral one; a name you gave stays
  std::string name = root["name"].asString(folder.filename().string());
  const std::string old_prefix = charaFolder(chara[you]) + " vs " + charaFolder(chara[opp]) + " - ";
  if (name.rfind(old_prefix, 0) == 0 && name.size() > 2 && name.back() == ')' && name.find(" (round ") != std::string::npos) {
    const std::string created = root["created"].asString();
    name = neutralName(chara[0], chara[1], root["source"]["kind"].asString() == "replay", round, timer_at_takeover,
                       created.size() >= 16 ? created.substr(11, 5) : created);
  }
  out.obj["name"] = jsonlite::string(name);
  jsonlite::Value chars = obj();
  chars.obj["p1"] = num(chara[0]);
  chars.obj["p2"] = num(chara[1]);
  out.obj["characters"] = chars;
  jsonlite::Value start = root["start"];
  for (const char *group : {"", "input_history", "pressed_again"}) {
    if (*group && !start[group].isObject()) continue;
    jsonlite::Value &g = *group ? start.obj[group] : start;
    jsonlite::Value y = g["you"], o = g["opponent"];
    g.obj.erase("you");
    g.obj.erase("opponent");
    g.obj[yk] = y;
    g.obj[ok] = o;
  }
  out.obj["start"] = start;
  jsonlite::Value scripts = obj(), ys = obj(), os = obj();
  ys.obj["file"] = jsonlite::string(scriptFile(you, chara[you]));
  ys.obj["then"] = jsonlite::string("idle");
  os.obj["file"] = jsonlite::string(scriptFile(opp, chara[opp]));
  os.obj["then"] = jsonlite::string(then);
  if (root["mixup_names"].size()) os.obj["mixup_names"] = root["mixup_names"];
  scripts.obj[yk] = ys;
  scripts.obj[ok] = os;
  out.obj["scripts"] = scripts;
  if (root["success"].size()) {
    jsonlite::Value practise = obj(), mine = obj();
    mine.obj["success"] = root["success"];
    practise.obj[yk] = mine;
    out.obj["practise"] = practise;
  }
  if (root["as_recorded"].isObject()) {
    jsonlite::Value rec = obj();
    rec.obj[yk] = root["as_recorded"]["you"];
    rec.obj[ok] = root["as_recorded"]["opponent"];
    out.obj["as_recorded_note"] = jsonlite::string("original inputs for the drift check; edit the .txt scripts, not this");
    out.obj["as_recorded"] = rec;
  }

  if (!writeText(folder / scriptFile(you, chara[you]), you_text) || !writeText(folder / scriptFile(opp, chara[opp]), opp_text) ||
      !writeText(folder / "context.csv", context_out) || !writeText(folder / "situation.json", writeSituationJson(out))) {
    error = "could not write the converted files";
    return false;
  }
  std::error_code ec;
  for (const char *old : {"opponent.txt", "you_lead_in.txt", "you_reference.txt"}) fs::remove(folder / old, ec);

  // situations/<P1>/<P2>/
  const fs::path base = libraryDir() / "situations";
  const fs::path target = base / charaFolder(chara[0]) / charaFolder(chara[1]) / folder.filename();
  if (target != folder) {
    fs::create_directories(target.parent_path(), ec);
    fs::rename(folder, target, ec);
    if (ec) {
      error = "converted, but could not move it to " + target.string();
      return false;
    }
    now = target;
  }
  followMove(folder.lexically_relative(base).generic_string(), now.lexically_relative(base).generic_string(), you);
  send<LogLevel::Verbose>(STR("[situation] converted {} from schema {}\n"), now.wstring(), schema);
  return true;
}

// ---- which character you practise as -----------------------------------------------------------------------------
// The characters you practised as, most recent first (library settings.json "practise_as"). The library starts on the
// side of the most recent one that's in the battle; Y still switches.

std::vector<int> practiseAs() {
  jsonlite::Value v;
  std::string e;
  std::vector<int> out;
  if (jsonlite::Parser(readText(libraryDir() / "settings.json")).parse(v, e)) {
    for (const auto &x : v["practise_as"].arr) out.push_back(static_cast<int>(x.asInt(-1)));
  }
  return out;
}

void rememberPractiseAs(int chara) {
  jsonlite::Value v;
  std::string e;
  if (!jsonlite::Parser(readText(libraryDir() / "settings.json")).parse(v, e) || !v.isObject()) {
    v = jsonlite::Value{};
    v.type = jsonlite::Value::Type::Object;
  }
  std::vector<int> list = {chara};
  for (int c : practiseAs()) {
    if (c != chara && list.size() < 8) list.push_back(c);
  }
  jsonlite::Value arr;
  arr.type = jsonlite::Value::Type::Array;
  for (int c : list) {
    jsonlite::Value n;
    n.type = jsonlite::Value::Type::Number;
    n.integer = c;
    n.num = c;
    arr.arr.push_back(n);
  }
  v.obj["practise_as"] = arr;
  std::error_code ec;
  fs::create_directories(libraryDir(), ec);
  writeText(libraryDir() / "settings.json", jsonlite::dump(v) + "\n");
}

// the side of the most recent character you practise as, if exactly one side has them; -1 if none applies
int rememberedSide(int chara0, int chara1) {
  if (chara0 == chara1) return -1;
  for (int c : practiseAs()) {
    if (c == chara0) return 0;
    if (c == chara1) return 1;
  }
  return -1;
}

// Build this rep's inputs: your lead-in and reference, the opponent's script (a mixup option chosen per rep), then
// its "then" behaviour. Returns the first input frame that differs from the recording (INT_MAX if none).
int buildRepInputs(Loaded &sit, std::vector<int> &chosen, std::vector<int> &starts) {
  static std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::vector<uint16_t> opp = sit.opp_scripted ? eddie::play(sit.opp_script, rng, chosen, &starts) : sit.opp_fixed;
  if (!sit.opp_scripted) {
    chosen.clear();
    starts.clear();
  }
  const size_t opp_len = opp.size();
  const size_t total = static_cast<size_t>(sit.lead_in + sit.length);
  std::vector<uint16_t> you = sit.lead;
  you.insert(you.end(), sit.reference.begin(), sit.reference.end());
  you.resize(std::max(you.size(), total), 0);
  opp.resize(std::max(opp_len, total), sit.then_input);
  auto &spec = sit.spec;
  spec.inputs.resize(std::max(you.size(), opp.size()));
  for (size_t i = 0; i < spec.inputs.size(); ++i) {
    spec.inputs[i] = {i < you.size() ? you[i] : uint16_t{0}, i < opp.size() ? opp[i] : uint16_t{0}};
  }
  // no takeover: your character plays its whole script too (the pad never takes over)
  spec.live_from = {sit.takeover ? sit.lead_in : INT_MAX, sit.then_dummy ? static_cast<int>(opp_len) : INT_MAX};

  int edit_from = INT_MAX;
  if (sit.rec_you.empty() && sit.rec_opp.empty()) return edit_from;
  for (size_t i = 0; i < static_cast<size_t>(sit.lead_in); ++i) {
    if (i >= sit.rec_you.size() || sit.lead[i] != sit.rec_you[i]) {
      edit_from = static_cast<int>(i);
      break;
    }
  }
  // the opponent is padded with "then" past the script: a script shorter than the recording counts as an edit there
  for (size_t i = 0; i < sit.rec_opp.size(); ++i) {
    if (i >= opp_len || opp[i] != sit.rec_opp[i]) {
      edit_from = std::min(edit_from, static_cast<int>(i));
      break;
    }
  }
  return edit_from;
}

// what grading needs to know about the current rep. Rep frame f plays input frame f - 1 (actionset::onInput), so an
// input frame k is rep frame k + 1: you take over on lead_in + 1.
grading::RepInfo repInfo() {
  grading::RepInfo r;
  const auto &sit = session.sit;
  r.you_side = you_side;
  r.takeover = sit.lead_in + 1;
  r.frames = std::max(0, actionset::framesSinceRebuild());
  if (sit.opp_scripted) {
    const auto &parts = sit.opp_script.parts;
    for (size_t i = 0; i < parts.size() && i < session.chosen.size(); ++i) {
      if (parts[i].size() < 2) continue; // fixed lines, not a mixup
      const int start = i < session.part_starts.size() ? session.part_starts[i] : -1;
      r.mixup_starts.push_back(start < 0 ? -1 : start + 1);
      r.mixup_chosen.push_back(session.chosen[i] < 0 ? -1 : session.chosen[i] + 1);
      const size_t m = r.mixup_names.size();
      r.mixup_names.push_back(m < sit.mixup_names.size() ? sit.mixup_names[m] : std::vector<std::string>{});
    }
  }
  return r;
}

std::wstring gradeText(const grading::Grade &g) {
  if (!g.graded) return L"";
  int pass = 0, counted = 0;
  for (const auto &r : g.results) {
    if (r.status == grading::Result::Skipped) continue;
    ++counted;
    pass += r.status == grading::Result::Pass;
  }
  std::wstring text;
  if (g.pass) {
    text = std::format(L"PASS {}/{}", pass, counted);
  } else {
    const auto &c = session.sit.success[g.first_fail];
    text = std::format(L"FAIL {}/{}: {} ({})", pass, counted, widen(c.label.empty() ? grading::describe(c, charaFolder(session.sit.opp_chara)) : c.label),
                       widen(g.results[g.first_fail].reason));
  }
  if (session.drift_frame >= 0) text += L"  [drifted: grade may be off]";
  return text;
}

// situation folders for a matchup, either character on either side, newest first (folder names start with the capture
// time). Schema 4 folders are situations/<P1>/<P2>/; old ones were situations/<you>/<opponent>/, so both orders cover
// those too.
std::vector<fs::path> listMatchup(int a, int b) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (const auto &[x, y] : {std::pair{a, b}, std::pair{b, a}}) {
    if (x == y && !out.empty()) break; // a mirror match is one folder
    const fs::path dir = libraryDir() / "situations" / charaFolder(x) / charaFolder(y);
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
      if (entry.is_directory(ec) && fs::exists(entry.path() / "situation.json", ec)) out.push_back(entry.path());
    }
    if (x == y) break;
  }
  std::sort(out.begin(), out.end(), [](const fs::path &p, const fs::path &q) { return p.filename() > q.filename(); });
  return out;
}

void logRep(const char *how) {
  const int frames = actionset::framesSinceRebuild();
  if (!session.active || frames <= 0) {
    event_log::discardRep();
    return;
  }
  // the rep's events (event_log.h) feed the grade. Reps aren't saved: the notice in game is the record
  std::vector<events::Event> evs;
  event_log::endRep(&evs);
  const grading::Grade grade = grading::evaluate(session.sit.success, evs, repInfo());
  session.last_grade = gradeText(grade);
  if (grade.graded) send<LogLevel::Verbose>(STR("[situation] rep {}: {}\n"), session.reps, session.last_grade);
  (void)how;
}

// puts back the counterattack settings startRep turned off (H, closing, a rep that couldn't start)
void restoreCounters() {
  if (session.counters) trainingsettings::writeCounters(battle_state, *session.counters);
  session.counters.reset();
}

// settle_first: wait for both characters to settle before the rebuild (actionset::settled); afterFrame calls this
// again with false when they have, or after SETTLE_MAX frames
std::wstring startRep(bool settle_first = true) {
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  auto &sit = session.sit;
  const int you = engine->players[you_side].entity->chara_id;
  const int opp = engine->players[1 - you_side].entity->chara_id;
  if (you != sit.you_chara || opp != sit.opp_chara) {
    session.active = false;
    return L"This situation is " + folderLabel(sit.you_chara, sit.opp_chara) + L", loaded is " + folderLabel(you, opp) +
           std::format(L" with you on P{} (Y switches)", you_side + 1);
  }
  sit.spec.map0 = you_side;
  if (settle_first && !actionset::settled()) {
    // let what was playing finish first (a press in the buffer, a projectile, a block, slowdown): nothing is fed
    // meanwhile, you have the pad, the dummy does what training mode tells it
    actionset::stopPlayback();
    session.settling = true;
    session.settle_frames = 0;
    session.checking = false;
    return L"";
  }
  session.settling = false;
  // the dummy guarding on its own overrides its script (DRIFT_DIARY 6, 12): read while training mode still controls it
  const auto *dummy = engine->players[1 - you_side].entity;
  session.dummy_guard = dummy->training_guard && dummy->training_guard2;
  // the dummy's counterattacks do moves the script doesn't have: off while the situation plays (DRIFT_DIARY 14)
  if (!session.counters) {
    session.counters = trainingsettings::readCounters(battle_state);
    if (session.counters) trainingsettings::writeCounters(battle_state, {});
  }
  // the drift dump compares this rep with the previous one of the same situation
  const std::string tid = sit.id + "#" + sit.variant;
  if (session.trace_id == tid && !session.trace.empty()) {
    session.prev_trace = std::move(session.trace);
    session.prev_drift = session.drift_frame;
    session.prev_snap = std::move(session.snap);
  } else {
    session.prev_trace.clear();
    session.prev_drift = -2;
    session.dumps = 0;
    session.prev_snap = {};
  }
  session.trace.clear();
  session.trace_id = tid;
  session.edit_from = buildRepInputs(sit, session.chosen, session.part_starts);
  const std::wstring error = actionset::rebuild(sit.spec);
  if (!error.empty()) {
    session.active = false;
    restoreCounters();
    return error;
  }
  session.snap = {actionset::rebuildSnapshot(you_side), actionset::rebuildSnapshot(1 - you_side)};
  event_log::beginRep(you_side, sit.id);
  session.horizon = grading::horizon(sit.success, repInfo());
  session.checking = !sit.context.empty();
  session.drift_frame = -1;
  session.drift_text.clear();
  ++session.reps;
  return L"";
}

// ---- drift dump ----------------------------------------------------------------------------------------------------
//
// Every frame of a rep (up to the end of context.csv plus 60), with every field the mod reads for both characters, the
// camera, and a hash of each side's input buffers. When a rep drifts, this rep up to the drift and the whole previous
// rep go to StriveFrameViewer_library/debug/drift_<time>_<situation folder>.csv, with the recorded state, action time
// and position next to this rep's frames. Diffing the two reps (or a rep against the recording) shows the first field
// that differs, often frames before the state does. At most 3 dumps per load of a situation. See docs/DEBUGGING.md.

uint32_t fnv1a(const uint8_t *p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}

void traceFrame(asw_engine *engine) {
  const int f = actionset::framesSinceRebuild();
  if (f < 0 || session.trace.size() > session.sit.context.size() + 60 || session.trace.size() > 4000) return;
  if (!session.trace.empty() && session.trace.back().frame >= f) return;
  Session::TraceRow r;
  r.frame = f;
  for (int k = 0; k < 2; ++k) {
    const int side = k == 0 ? you_side : 1 - you_side;
    r.side[k] = actionset::readSide(engine, side);
    const InputHistory h = actionset::readHistory(engine, side);
    r.history[k] = fnv1a(h.data(), h.size());
  }
  r.camera = actionset::readCamera();
  r.shift = actionset::positionShift();
  session.trace.push_back(std::move(r));
}

void writeDriftDump(int drift_frame) {
  if (session.dumps >= 3) return;
  std::error_code ec;
  const fs::path dir = libraryDir() / "debug";
  fs::create_directories(dir, ec);
  const fs::path file = dir / ("drift_" + localTime("%Y%m%d_%H%M%S") + "_" + session.sit.folder.filename().string() + ".csv");
  std::ofstream f(file, std::ios::trunc);
  if (!f) return;
  ++session.dumps;
  const auto &sit = session.sit;
  f << "# drift dump (docs/DEBUGGING.md): " << sit.name << " (" << sit.folder.filename().string() << ")"
    << (sit.variant.empty() ? "" : ", variant " + sit.variant) << ", game build " << GAME_BUILD << "\n"
    << "# " << narrow(session.drift_text) << "; rep " << session.reps << "; previous rep: "
    << (session.prev_drift == -2 ? "none" : session.prev_drift < 0 ? "no drift" : std::format("drifted at frame {}", session.prev_drift))
    << "; takeover frame " << (sit.takeover ? std::to_string(sit.lead_in) : "none") << "; camera shift " << actionset::positionShift()
    << "; you are P" << (you_side + 1) << "\n"
    << "# pos_x: relative to the stage middle, as in context.csv (pos_x_raw: as the game holds it)\n";
  f << "rep,frame,cam_center,cam_left,cam_right";
  for (const char *k : {"you", "opp"}) {
    f << ',' << k << "_state," << k << "_action_time," << k << "_pos_x," << k << "_pos_x_raw," << k << "_pos_y," << k << "_vel_x," << k << "_vel_y,"
      << k << "_pushback," << k << "_facing," << k << "_hp," << k << "_tension," << k << "_burst," << k << "_risc," << k << "_can_act," << k
      << "_in_hitstun," << k << "_hitstun," << k << "_in_blockstun," << k << "_blockstun," << k << "_hitstop," << k << "_flags0," << k << "_flags1," << k << "_flags2,"
      << k << "_flags3," << k << "_flags4," << k << "_enable," << k << "_attack," << k << "_input," << k << "_history," << k << "_rec_state,"
      << k << "_rec_action_time," << k << "_rec_pos_x";
  }
  f << '\n';
  auto rows = [&](const char *label, const std::vector<Session::TraceRow> &trace, int until) {
    for (const auto &r : trace) {
      if (until >= 0 && r.frame > until) break;
      f << label << ',' << r.frame << ',' << r.camera.center << ',' << r.camera.left << ',' << r.camera.right;
      for (int k = 0; k < 2; ++k) {
        const SideState &x = r.side[k];
        f << ',' << x.state << ',' << x.action_time << ',' << (x.pos_x - r.camera.stage_mid * 1000 - r.shift) << ',' << x.pos_x
          << ',' << x.pos_y << ',' << x.vel_x << ',' << x.vel_y << ',' << x.pushback << ',' << x.facing << ',' << x.hp << ',' << x.tension << ','
          << x.burst << ',' << x.risc << ',' << (x.can_act ? 1 : 0) << ',' << (x.in_hitstun ? 1 : 0) << ',' << x.hitstun << ','
          << (x.in_blockstun ? 1 : 0) << ',' << x.blockstun << ',' << x.hitstop;
        for (unsigned fl : x.flags) f << ',' << hex(fl, 8);
        f << ',' << hex(x.enable_flag, 8) << ',' << hex(x.attack_flag, 8) << ',' << hex(static_cast<unsigned>(x.input), 4) << ','
          << hex(r.history[k], 8);
        if (r.frame >= 0 && r.frame < static_cast<int>(sit.context.size())) {
          const auto &w = sit.context[r.frame][k];
          f << ',' << w.state << ',' << w.action_time << ',' << w.pos_x;
        } else {
          f << ",,,";
        }
      }
      f << '\n';
    }
  };
  rows("this", session.trace, drift_frame);
  rows("previous", session.prev_trace, -1);
  // both characters' memory as rebuilt, this rep and the previous one (tools/debug/memory_diff.py): "SFVSNAP1", a
  // count, then per block a 16-byte label ("this/you", "previous/opp", ...), its size and its bytes
  {
    fs::path bin = file;
    bin.replace_extension(".bin");
    std::ofstream b(bin, std::ios::binary | std::ios::trunc);
    const std::pair<const char *, const std::vector<uint8_t> *> blocks[] = {
        {"this/you", &session.snap[0]}, {"this/opp", &session.snap[1]}, {"previous/you", &session.prev_snap[0]}, {"previous/opp", &session.prev_snap[1]}};
    uint32_t count = 0;
    for (const auto &[label, bytes] : blocks) count += bytes->empty() ? 0 : 1;
    b.write("SFVSNAP1", 8);
    b.write(reinterpret_cast<const char *>(&count), 4);
    for (const auto &[label, bytes] : blocks) {
      if (bytes->empty()) continue;
      char name[16] = {};
      std::memcpy(name, label, std::min(sizeof(name) - 1, std::strlen(label)));
      const uint32_t size = static_cast<uint32_t>(bytes->size());
      b.write(name, sizeof(name));
      b.write(reinterpret_cast<const char *>(&size), 4);
      b.write(reinterpret_cast<const char *>(bytes->data()), size);
    }
  }
  send<LogLevel::Warning>(STR("[situation] drift details: {}\n"), file.wstring());
}

// Drift check (13 Dec 2026). After each frame of a rep, compare both characters with the recording (state, frame in
// the state, stage-relative position). While both sides are playing recorded inputs (the lead-in) any difference is
// drift. After the handover your own different choices legitimately change things: your character differing first
// means you went off script and the check stops; the opponent differing while you still match is drift. The check also
// stops at the first edited input frame (the opponent is meant to differ from there).
void checkDrift(asw_engine *engine) {
  if (!session.checking) return;
  const int f = actionset::framesSinceRebuild(); // f frames simulated: compare with context offset f
  const auto &sit = session.sit;
  if (f < 1) return;
  if (f > session.edit_from || f >= static_cast<int>(sit.context.size())) {
    session.checking = false;
    return;
  }
  const int stage_mid = actionset::readCamera().stage_mid;
  const int rec_mid = sit.source_stage_mid; // positions in context.csv are relative to the recorded stage's middle
  std::array<Loaded::Pose, 2> live;
  std::array<int, 2> raw_x{};
  for (int k = 0; k < 2; ++k) {
    const SideState x = actionset::readSide(engine, k == 0 ? you_side : 1 - you_side);
    raw_x[k] = x.pos_x;
    live[k] = {x.state, x.action_time, x.pos_x - stage_mid * 1000 - actionset::positionShift(), x.pos_y};
  }
  const auto &want = sit.context[f];
  // While thrown (CmnActLockWait and the like) the game holds a position that isn't a place on the stage, so moving the
  // moment onto another stage doesn't move it: compare it as the game had it (found 19 Dec 2026: a throw reported as
  // drift by exactly the stage shift)
  auto same = [&](int k) {
    const auto &a = live[k], &b = want[k];
    if (a.state != b.state || a.action_time != b.action_time || a.pos_y != b.pos_y) return false;
    return a.pos_x == b.pos_x || raw_x[k] == b.pos_x + rec_mid * 1000;
  };
  const bool you_ok = same(0), opp_ok = same(1);
  if (you_ok && opp_ok) return;
  if (f > sit.lead_in && !you_ok) {
    session.checking = false; // you went off script: differences from here are yours
    return;
  }
  const int k = opp_ok ? 0 : 1;
  session.checking = false;
  session.drift_frame = f;
  session.drift_text = std::format(L"DRIFT frame {}: {} {}@{} x{} (recorded {}@{} x{})", f, k ? L"opponent" : L"you", widen(live[k].state),
                                   live[k].action_time, live[k].pos_x, widen(want[k].state), want[k].action_time, want[k].pos_x);
  send<LogLevel::Warning>(STR("[situation] {}: {}\n"), widen(sit.name), session.drift_text);
  writeDriftDump(f);
}

} // namespace

// ---- public ----

void situation::afterFrame(AREDGameState_Battle *GameState) {
  if (GameState) battle_state = GameState;
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return;
  capture(engine);

  if (tag.active) {
    if (buffer.empty() || buffer.back().frame < tag.frame) {
      tag.active = false;
      notice(L"Tag cancelled: the replay moved back before the tagged frame");
    } else if (buffer.back().frame - tag.frame >= MAX_TAG_FRAMES) {
      notice(finishTag());
    }
  }

  if (session.active && !session.stopped && session.settling && getGameMode() == GAME_MODE_TRAINING) {
    const bool calm = actionset::settled();
    if (calm || ++session.settle_frames >= SETTLE_MAX) {
      if (!calm) {
        send<LogLevel::Warning>(STR("[situation] {}: started without waiting any longer ({} frames): {}\n"), widen(session.sit.name),
                                SETTLE_MAX, actionset::unsettledReason());
      }
      reset_due = true; // beforeTick starts the rep
    }
    return;
  }
  if (session.active && !session.stopped && getGameMode() == GAME_MODE_TRAINING) {
    traceFrame(engine);
    checkDrift(engine);
  }
  if (session.active && !session.stopped && session.sit.auto_reset && getGameMode() == GAME_MODE_TRAINING) {
    const int frames = actionset::framesSinceRebuild();
    if (frames < 0) {
      session.active = false; // something else rebuilt or the battle restarted
    } else if (frames >= std::max(session.sit.lead_in + session.sit.length, session.horizon) + RESET_GRACE) {
      // a grading window that runs past the situation's length keeps the rep going until it closes
      reset_due = true;
    }
  }
}

void situation::beforeTick() {
  if (!reset_due) return;
  reset_due = false;
  if (!session.active) return;
  if (session.settling) { // settled (or waited long enough): the rep that was due starts now
    if (const std::wstring error = startRep(false); !error.empty()) notice(error);
    return;
  }
  logRep("auto");
  const std::wstring last = repSummary();
  const std::wstring error = startRep();
  if (!error.empty()) notice(error);
  else if (!last.empty()) notice(last);
}

void situation::toggleTag() {
  if (tag.active) {
    notice(finishTag());
    return;
  }
  if (buffer.empty()) {
    notice(L"Nothing to tag yet (wait for the round to start)");
    return;
  }
  tag.active = true;
  tag.frame = buffer.back().frame;
  tag.takeover = -1;
  tag.replay = getGameMode() == GAME_MODE_REPLAY;
  notice(std::format(L"Tag start at frame {}: I marks where the player takes over, T ends", tag.frame));
}

void situation::markTakeover() {
  if (!tag.active || buffer.empty()) {
    notice(L"Press T first to start a tag, then I where you want to take over");
    return;
  }
  tag.takeover = buffer.back().frame;
  notice(std::format(L"You take over here: {} frames after the tag start", tag.takeover - tag.frame));
}

void situation::toggleYouSide() {
  if (getGameMode() != GAME_MODE_TRAINING) {
    notice(L"Y picks the character you practise as, in training. Tags save both characters.");
    return;
  }
  you_side = 1 - you_side;
  you_side_chosen = true;
  std::wstring who;
  if (!buffer.empty()) who = L" (" + widen(charaFolder(buffer.back().side[you_side].chara)) + L")";
  notice(std::format(L"You are P{}{}", you_side + 1, who));
  if (library.open) { // list the situations from the new side
    library.open = false;
    toggleLibrary();
  }
}

int situation::youSide() { return you_side; }

namespace {

std::wstring finishTag() {
  tag.active = false;
  if (buffer.empty()) return L"Tag lost: nothing captured";
  // find the tagged frame
  size_t tagged = buffer.size();
  for (size_t i = buffer.size(); i-- > 0;) {
    if (buffer[i].frame == tag.frame) {
      tagged = i;
      break;
    }
  }
  if (tagged == buffer.size()) return L"Tag lost: the tagged frame is no longer in memory";
  const size_t end = buffer.size() - 1;
  for (size_t i = tagged + 1; i <= end; ++i) {
    if (buffer[i].frame != buffer[i - 1].frame + 1 || buffer[i].round != buffer[tagged].round) {
      return L"Tag discarded: frames are missing in the span (seek or round end while tagging?)";
    }
  }

  // buttons newly pressed by `side` on the PRESS_WINDOW frames up to and including k (frames missing from memory count
  // as press-free)
  auto recentPresses = [&](size_t k, int side) -> uint16_t {
    uint16_t pressed = 0;
    for (size_t j = k + 1; j-- > 0 && k - j < static_cast<size_t>(PRESS_WINDOW);) {
      if (j == 0 || buffer[j - 1].frame != buffer[j].frame - 1) break;
      const uint16_t now = static_cast<uint16_t>(buffer[j].side[side].input) & BUTTON_BITS;
      const uint16_t before = static_cast<uint16_t>(buffer[j - 1].side[side].input) & BUTTON_BITS;
      pressed |= now & ~before;
    }
    return pressed;
  };
  // Round-start lock (replays): the clock hasn't started and nobody can act; a press made now comes out on the first
  // free frame. Training has no lock, so starting earlier would make it come out early instead: the start stays on the
  // last lock frame and the press is fed again on the next frame (below).
  // Detected as: replay, round timer still full (99 s) and not moving. The full-timer check keeps super-flash freezes
  // and the frozen training timer out of it.
  auto inLock = [&](size_t k) {
    return tag.replay && k > 0 && buffer[k].timer == ROUND_TIMER_FULL && buffer[k - 1].timer == ROUND_TIMER_FULL;
  };

  // A tag inside the round-start lock moves forward to the lock's last frame: training has no lock, so anything recorded
  // during it (held directions, buffered presses) would come out early (found 13 Dec 2026: a tag 26 frames before the
  // round began)
  size_t tag_moved = 0;
  while (inLock(tagged) && tagged < end && inLock(tagged + 1)) {
    ++tagged;
    ++tag_moved;
  }
  if (tag_moved) {
    send<LogLevel::Verbose>(STR("[situation] tag was inside the round-start lock: moved forward {} frames\n"), tag_moved);
  }

  // where you take over (I): default the tag start; never before it, and never inside the round-start lock
  size_t handover = tagged;
  if (tag.takeover >= 0) {
    for (size_t i = tagged; i <= end; ++i) {
      if (buffer[i].frame == tag.takeover) handover = i;
    }
  }
  while (inLock(handover) && handover < end && inLock(handover + 1)) ++handover;

  // no half actions and no buffered presses: the start is the nearest frame where both characters are in neutral or a
  // reaction, with no button pressed just before. Searched back from the tag first (up to MAX_MOVE_BACK, as far as
  // memory holds the frames), then forward up to START_FORWARD (20 Dec 2026: tags failed when a replay had just been
  // rewound, so few frames were in memory before the tag, or when nobody was neutral in the frames before it).
  // Why frames fail is counted for the log and the message.
  int airborne = 0, busy = 0, pressed = 0;
  std::array<uint16_t, 2> repress{};
  auto startable = [&](size_t k) {
    const Frame &f = buffer[k];
    bool ok = true;
    for (int s = 0; s < 2; ++s) {
      if (f.side[s].pos_y > 0) ++airborne, ok = false;
      else if (!actionset::rebuildable(f.side[s])) ++busy, ok = false;
    }
    if (!ok) return false;
    const std::array<uint16_t, 2> presses = {recentPresses(k, 0), recentPresses(k, 1)};
    if (!presses[0] && !presses[1]) return true;
    if (inLock(k)) { // held through the round-start lock: pressed again on the first frame (below)
      repress = presses;
      return true;
    }
    ++pressed;
    return false;
  };
  size_t start = tagged, searched_back = 0;
  bool found = false;
  for (size_t k = tagged;; --k) {
    if (startable(k)) {
      start = k;
      found = true;
      break;
    }
    if (k == 0 || tagged - k >= static_cast<size_t>(actionset::MAX_MOVE_BACK) || buffer[k - 1].frame != buffer[k].frame - 1 ||
        buffer[k - 1].round != buffer[k].round)
      break;
    ++searched_back;
  }
  for (size_t k = tagged + 1; !found && k <= end && k - tagged <= static_cast<size_t>(START_FORWARD) &&
                              end - k >= static_cast<size_t>(MIN_LENGTH);
       ++k) {
    if (startable(k)) {
      start = k;
      found = true;
    }
  }
  if (!found) {
    const std::wstring why = std::format(L"Not saved: no frame from {} before the tag to {} after where both characters are "
                                         L"grounded, in neutral or a reaction, and not holding a fresh button press "
                                         L"(frames failing: airborne {}, mid-action {}, fresh press {})",
                                         searched_back, START_FORWARD, airborne, busy, pressed);
    send<LogLevel::Verbose>(STR("[situation] {}\n"), why);
    return why;
  }
  if (start > tagged) {
    send<LogLevel::Verbose>(STR("[situation] no start before the tag: starts {} frames after it\n"), start - tagged);
    if (handover < start) handover = start;
  }

  const Frame &s0 = buffer[start];

  // A press held through the lock: make it a fresh press on the frame after the start. The history must show the button
  // up at the start (current and previous RECFLG, and the newest history entry), or the game sees it as still held.
  std::array<InputHistory, 2> history = s0.history;
  for (int s = 0; s < 2; ++s) {
    if (!repress[s]) continue;
    for (int member = 0; member < 3; ++member) {
      uint8_t *a = history[s].data() + member * 0x7E;
      auto clear = [&](size_t off) {
        uint16_t v;
        std::memcpy(&v, a + off, 2);
        v = static_cast<uint16_t>(v & ~repress[s]);
        std::memcpy(a + off, &v, 2);
      };
      clear(0x0); // m_PreRecFlg
      clear(0x2); // m_CurRecFlg
      uint16_t index;
      std::memcpy(&index, a + 0x7C, 2);
      if (index < 30) clear(0x4 + index * 2); // m_RecFlgList[m_CurIndex]
    }
    send<LogLevel::Verbose>(STR("[situation] P{} held 0x{:04X} through the round-start lock: pressed again on the first frame\n"), s + 1,
                            static_cast<unsigned>(repress[s]));
  }
  const int lead_in = static_cast<int>(handover - start);
  const int length = static_cast<int>(end - handover);
  const int stage_mid = s0.camera.stage_recorded ? s0.camera.stage_mid : 0;

  // facing-relative inputs per character: the input fed on frame j is read with the facing it had after frame j - 1
  std::array<std::vector<uint16_t>, 2> inputs;
  for (size_t j = start + 1; j <= end; ++j) {
    const Frame &prev = buffer[j - 1];
    const Frame &cur = buffer[j];
    for (int s = 0; s < 2; ++s) {
      uint16_t flags = static_cast<uint16_t>(cur.side[s].input);
      if (j == start + 1) flags |= repress[s];
      if (prev.side[s].facing) flags = mirror(flags);
      inputs[s].push_back(flags);
    }
  }

  // neutral: P1 and P2 as recorded; either can be practised later
  const std::array<int, 2> chara = {s0.side[0].chara, s0.side[1].chara};
  const int round = buffer[handover].round;
  const std::string id = randomId();
  const std::string stamp = localTime("%Y%m%d_%H%M%S");
  const std::string name = neutralName(chara[0], chara[1], tag.replay, round, buffer[handover].timer, localTime("%H:%M"));
  const fs::path folder = libraryDir() / "situations" / charaFolder(chara[0]) / charaFolder(chara[1]) / (stamp + "_" + id);
  std::error_code ec;
  fs::create_directories(folder, ec);
  if (ec) return L"Not saved: could not create " + folder.wstring();

  {
    std::ofstream f(folder / "situation.json", std::ios::out | std::ios::trunc | std::ios::binary);
    if (!f) return L"Not saved: could not write situation.json";
    const auto &cam = s0.camera;
    f << "{\n"
      << "  \"schema\": " << SCHEMA << ",\n"
      << "  \"id\": " << jsonlite::quote(id) << ",\n"
      << "  \"name\": " << jsonlite::quote(name) << ",\n"
      << "  \"notes\": \"\",\n"
      << "  \"tags\": [],\n"
      << "  \"created\": " << jsonlite::quote(localTime("%Y-%m-%dT%H:%M:%S")) << ",\n"
      << "  \"game_build\": " << jsonlite::quote(GAME_BUILD) << ",\n"
      << "  \"mod_version\": " << jsonlite::quote(SITUATION_LIBRARY_VERSION) << ",\n"
      << "  \"characters\": { \"p1\": " << chara[0] << ", \"p2\": " << chara[1] << " },\n"
      << "  \"length_frames\": " << length << ",\n"
      << "  \"start\": {\n"
      << "    \"method\": \"semantic\",\n"
      << "    \"frames_before_tag\": " << lead_in << ",\n"
      // nobody takes over until you choose where in the app, unless you pressed I while tagging
      << "    \"takeover\": " << (tag.takeover >= 0 ? "true" : "false") << ",\n"
      << "    \"stage_relative\": true,\n"
      << "    \"camera\": { \"center\": " << (cam.center - stage_mid) << ", \"left\": " << (cam.left - stage_mid)
      << ", \"right\": " << (cam.right - stage_mid) << " },\n"
      << "    \"p1\": " << sideJson(s0.side[0], stage_mid, "    ") << ",\n"
      << "    \"p2\": " << sideJson(s0.side[1], stage_mid, "    ") << ",\n"
      << "    \"input_history\": {\n"
      << "      \"p1\": " << jsonlite::quote(historyHex(history[0])) << ",\n"
      << "      \"p2\": " << jsonlite::quote(historyHex(history[1])) << "\n"
      << "    },\n"
      << "    \"pressed_again\": { \"p1\": \"" << hex(repress[0], 4) << "\", \"p2\": \"" << hex(repress[1], 4) << "\" }\n"
      << "  },\n"
      << "  \"source\": { \"kind\": \"" << (tag.replay ? "replay" : "training") << "\", \"round\": " << buffer[tagged].round
      << ", \"game_frame\": " << buffer[tagged].frame << ", \"stage_mid\": " << stage_mid << " },\n"
      << "  \"reset\": { \"mode\": \"auto\", \"after_frames\": " << length << " },\n"
      << "  \"scripts\": {\n"
      << "    \"p1\": { \"file\": " << jsonlite::quote(scriptFile(0, chara[0])) << ", \"then\": \"idle\" },\n"
      << "    \"p2\": { \"file\": " << jsonlite::quote(scriptFile(1, chara[1])) << ", \"then\": \"idle\" }\n"
      << "  },\n"
      << "  \"as_recorded_note\": \"original inputs for the drift check; edit the .txt scripts, not this\",\n"
      << "  \"as_recorded\": {\n"
      << "    \"p1\": " << rleJson(inputs[0]) << ",\n"
      << "    \"p2\": " << rleJson(inputs[1]) << "\n"
      << "  }\n"
      << "}\n";
  }

  // one editable script per character, as Eddienput playback files (eddie.h)
  for (int s = 0; s < 2; ++s) {
    std::ofstream f(folder / scriptFile(s, chara[s]), std::ios::out | std::ios::trunc | std::ios::binary);
    if (!f) return L"Not saved: could not write " + widen(scriptFile(s, chara[s]));
    f << eddie::write(inputs[s], scriptComments(s, chara[s], chara[0], chara[1], round, lead_in, inputs[s].size()));
  }

  // context.csv: per-frame state for checking playback later (offset 0 = start frame, tag at frames_before_tag)
  {
    std::ofstream f(folder / "context.csv", std::ios::out | std::ios::trunc);
    if (f) {
      f << "offset,game_frame,timer";
      for (const char *p : {"p1", "p2"}) {
        f << ',' << p << "_state," << p << "_action_time," << p << "_pos_x," << p << "_pos_y," << p << "_vel_x," << p << "_hp,"
          << p << "_tension," << p << "_risc," << p << "_can_act," << p << "_in_hitstun," << p << "_in_blockstun," << p << "_input";
      }
      f << '\n';
      const size_t first = start >= static_cast<size_t>(CONTEXT_BEFORE) ? start - CONTEXT_BEFORE : 0;
      for (size_t i = first; i <= end; ++i) {
        const Frame &fr = buffer[i];
        if (fr.round != s0.round) continue;
        f << static_cast<long long>(i) - static_cast<long long>(start) << ',' << fr.frame << ',' << fr.timer;
        for (int s = 0; s < 2; ++s) {
          const SideState &x = fr.side[s];
          f << ',' << x.state << ',' << x.action_time << ',' << (x.pos_x - stage_mid * 1000) << ',' << x.pos_y << ',' << x.vel_x << ','
            << x.hp << ',' << x.tension << ',' << x.risc << ',' << (x.can_act ? 1 : 0) << ',' << (x.in_hitstun ? 1 : 0) << ','
            << (x.in_blockstun ? 1 : 0) << ',' << hex(static_cast<unsigned>(x.input), 4);
        }
        f << '\n';
      }
    }
  }

  send<LogLevel::Verbose>(STR("[situation] saved {} ({} frames before the tag, {} after)\n"), folder.wstring(), lead_in, length);
  const std::wstring moved = start > tagged ? std::format(L"start moved forward {}", start - tagged)
                                            : std::format(L"start moved back {}", tagged - start);
  return std::format(L"Saved {} ({} frames, {}{})", widen(name), length, moved,
                     tag_moved ? std::format(L", tag moved {} frames to the end of the round-start lock", tag_moved) : std::wstring());
}

} // namespace

namespace {

// load a situation as the character on your side (you_side) against the other loaded character
std::wstring loadFolder(const fs::path &folder, const std::string &variant = "") {
  if (session.active) logRep("switched");
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  const int you = engine->players[you_side].entity->chara_id, opp = engine->players[1 - you_side].entity->chara_id;
  Header h;
  std::string error;
  if (!readHeader(folder, h, error)) return L"Could not load " + folder.filename().wstring() + L": " + widen(error);
  const int slot = slotFor(h.chara, you, opp, you_side);
  if (slot < 0) {
    return L"This situation is " + folderLabel(h.chara[0], h.chara[1]) + L", loaded is " + folderLabel(you, opp);
  }
  Loaded loaded;
  if (!loadFile(folder, loaded, error, slot, variant)) {
    session.active = false;
    return L"Could not load " + folder.filename().wstring() + L": " + widen(error);
  }
  rememberPractiseAs(you);
  session.sit = std::move(loaded);
  session.loaded_at = unixNow();
  session.stopped = false;
  session.reps = 0;
  session.last_grade.clear();
  session.active = true;
  const std::wstring rep_error = startRep();
  if (!rep_error.empty()) return rep_error;
  const size_t conds = session.sit.success.size();
  return widen(session.sit.name) + (session.sit.build_mismatch ? L" (saved on another game version)" : L"") +
         (conds ? std::format(L"  (graded: {} condition{})", conds, conds == 1 ? L"" : L"s") : L"");
}

std::string seconds(int frames) { return std::format("{:.1f} s", frames / 60.0); }

} // namespace

std::wstring situation::toggleLibrary() {
  if (library.open) {
    library.open = false;
    return L"";
  }
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  library = Library{};
  if (!you_side_chosen) {
    const int remembered = rememberedSide(engine->players[0].entity->chara_id, engine->players[1].entity->chara_id);
    if (remembered >= 0) you_side = remembered;
  }
  library.you = engine->players[you_side].entity->chara_id;
  library.opp = engine->players[1 - you_side].entity->chara_id;
  int converted = 0;
  for (fs::path folder : listMatchup(library.you, library.opp)) {
    Entry e;
    std::string error;
    Header h;
    // situations saved before 17 Dec 2026 are converted on the spot (and may move folder)
    if (readHeader(folder, h, error) && h.schema != SCHEMA) {
      fs::path now;
      if (migrateFolder(folder, now, error)) {
        folder = now;
        ++converted;
        readHeader(folder, h, error);
      }
    }
    e.folder = folder;
    Loaded l;
    const int slot = error.empty() ? slotFor(h.chara, library.you, library.opp, you_side) : -1;
    if (error.empty() && slot < 0) error = "characters don't match";
    if (error.empty() && loadFile(folder, l, error, slot)) {
      e.name = l.name;
      e.created = l.created;
      e.lead_in = l.lead_in;
      e.length = l.length;
    } else {
      e.name = folder.filename().string();
      e.error = error;
    }
    // then each variant, right under it
    jsonlite::Value root;
    std::string perr;
    const bool parsed = e.error.empty() && jsonlite::Parser(readText(folder / "situation.json")).parse(root, perr);
    const auto variants = parsed ? variantList(root) : std::vector<std::pair<std::string, std::string>>{};
    e.variants = static_cast<int>(variants.size());
    library.all.push_back(e);
    for (const auto &[id, vname] : variants) {
      Entry ve;
      ve.folder = folder;
      ve.variant = id;
      ve.created = e.created;
      std::string verr;
      Loaded vl;
      if (loadFile(folder, vl, verr, slot, id)) {
        ve.name = vname;
        ve.lead_in = vl.lead_in;
        ve.length = vl.length;
      } else {
        ve.name = vname;
        ve.error = verr;
      }
      library.all.push_back(std::move(ve));
    }
  }
  if (converted) notice(std::format(L"Converted {} situation{} to the new format", converted, converted == 1 ? L"" : L"s"));
  // newest first; a situation's variants stay under it in their order
  std::stable_sort(library.all.begin(), library.all.end(), [](const Entry &a, const Entry &b) { return a.folder.filename() > b.folder.filename(); });
  Library::View all{"All", {}};
  for (size_t i = 0; i < library.all.size(); ++i) all.items.push_back(i);
  library.views.push_back(std::move(all));
  loadDecks();
  // reopen on the deck last used, if it still has situations here
  int start_view = 0;
  for (size_t v = 0; v < library.views.size(); ++v) {
    if (library.views[v].name == last_view) start_view = static_cast<int>(v);
  }
  showView(start_view);
  library.open = true;
  return L"";
}

bool situation::libraryOpen() { return library.open; }

std::filesystem::path situation::libraryPath() { return libraryDir(); }
std::string situation::characterFolder(int chara_id) { return charaFolder(chara_id); }
void situation::notifyText(const std::wstring &text) { notice(text); }

// The companion app's Play button writes StriveFrameViewer_library/play.json: {"path": "P1/P2/<folder>", "variant": "",
// "time": <unix seconds>}. Checked twice a second in training; a request older than 15 s is ignored (it was sent
// before the game got here). The answer goes to play_result.json: {"time": <the request's>, "message": "..."}.
static bool reloadFiles(std::wstring &error);

void situation::pollPlayRequest() {
  static int tick = 0;
  static fs::file_time_type seen{};
  if (++tick % 30) return;
  // edits saved in the app (or a text editor) to the loaded situation: load them and start the rep again
  bool reloaded = false;
  if (session.active) {
    std::error_code mec;
    auto newest = fs::last_write_time(session.sit.folder / "situation.json", mec);
    for (const auto &file : session.sit.files) {
      std::error_code ec2;
      const auto t = fs::last_write_time(session.sit.folder / file, ec2);
      if (!ec2) newest = std::max(newest, t);
    }
    if (!mec && newest != session.sit.mtime) {
      reloaded = true;
      if (session.stopped) {
        // stopped: load the edits but don't rebuild. A rebuild here would leave both characters mid-move with no
        // script playing (a crash on 19 Dec 2026 followed one; docs/DEBUGGING.md). F9 plays the edited version.
        std::wstring note;
        notice(reloadFiles(note) ? L"Edits loaded: F9 plays them" : L"Edit not loaded: " + note);
      } else {
        notice(reset());
      }
    }
  }
  // tell the app the game is here and what it has loaded (it says what's wrong when this is missing or old)
  const int64_t unix_now = unixNow();
  if (tick % 120 == 0 || reloaded) {
    std::error_code dir_ec;
    fs::create_directories(libraryDir(), dir_ec);
    std::ofstream hb(libraryDir() / "game_status.json", std::ios::trunc);
    hb << "{\"time\": " << unix_now << ", \"mode\": \"training\", \"mod_version\": " << jsonlite::quote(SITUATION_LIBRARY_VERSION);
    if (session.active) {
      const fs::path rel = session.sit.folder.lexically_relative(libraryDir() / "situations");
      hb << ", \"loaded\": {\"path\": " << jsonlite::quote(rel.generic_string()) << ", \"variant\": " << jsonlite::quote(session.sit.variant)
         << ", \"loaded_at\": " << session.loaded_at << ", \"as\": \"" << slotKey(session.sit.you_slot) << "\"}";
    }
    hb << "}\n";
  }
  const fs::path file = libraryDir() / "play.json";
  std::error_code ec;
  const auto mtime = fs::last_write_time(file, ec);
  if (ec || mtime == seen) return;
  seen = mtime;
  jsonlite::Value v;
  std::string error;
  if (!jsonlite::Parser(readText(file)).parse(v, error)) return;
  const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  const int64_t sent = v["time"].asInt(0);
  if (now - sent > 15 || now - sent < -15) return;
  (void)unix_now;
  const std::string rel = v["path"].asString();
  std::wstring message;
  if (rel.empty() || rel.find("..") != std::string::npos) message = L"Bad situation path";
  else {
    library.open = false;
    message = loadFolder(libraryDir() / "situations" / fs::path(rel), v["variant"].asString());
  }
  notice(message);
  std::ofstream out(libraryDir() / "play_result.json", std::ios::trunc);
  out << "{\"time\": " << sent << ", \"message\": " << jsonlite::quote(narrow(message)) << "}\n";
}

std::wstring situation::toggleReveal() {
  reveal = !reveal;
  return reveal ? L"Reveal on: after each rep, shows which mixup option came up" : L"Reveal off";
}

std::wstring situation::libraryKeys(bool up, bool down, bool left, bool right, bool select) {
  if (!library.open) return L"";
  if (library.picking && left) { // back to the list
    const int back = library.picking_from;
    showView(library.view);
    library.cursor = std::clamp(back, 0, std::max(0, static_cast<int>(library.entries.size()) - 1));
    return L"";
  }
  const int views = static_cast<int>(library.views.size());
  if (!library.picking && (left || right) && views > 1) showView((library.view + (right ? 1 : views - 1)) % views);
  const int n = static_cast<int>(library.entries.size());
  if (n == 0) return L"";
  if (up) library.cursor = (library.cursor + n - 1) % n;
  if (down) library.cursor = (library.cursor + 1) % n;
  if (!select) return L"";
  const Entry e = library.entries[library.cursor];
  if (!e.error.empty()) return L"Can't load " + widen(e.name) + L": " + widen(e.error);
  // a situation with variants: pick the original or one of them
  if (!library.picking && e.variant.empty() && e.variants > 0) {
    library.picking_from = library.cursor;
    library.picking_name = e.name;
    std::vector<Entry> versions;
    for (const auto &x : library.all) {
      if (x.folder == e.folder) versions.push_back(x);
    }
    library.entries = std::move(versions);
    library.entries[0].name = "Original";
    library.picking = true;
    library.cursor = 0;
    for (size_t i = 0; i < library.entries.size(); ++i) {
      if (session.active && library.entries[i].folder == session.sit.folder && library.entries[i].variant == session.sit.variant)
        library.cursor = static_cast<int>(i);
    }
    return L"";
  }
  // the characters could have changed under the open list (character select is outside training, but be safe)
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  library.open = false;
  return loadFolder(e.folder, e.variant);
}

situation::LibraryView situation::libraryView() {
  LibraryView view;
  if (!library.open) return view;
  const int n = static_cast<int>(library.entries.size());
  view.title = std::format(L"Library: {}   (you play {} on P{}, Y switches)", folderLabel(library.you, library.opp),
                           widen(charaFolder(library.you)), you_side + 1);
  if (library.picking) view.title = L"Library: " + widen(library.picking_name) + L": the original or a variant";
  else if (library.views.size() > 1) {
    view.title += std::format(L"   < {} >   ({} of {})", widen(library.views[library.view].name), library.view + 1, library.views.size());
  }
  if (n == 0) {
    view.rows.push_back({L"No situations for this matchup yet. Tag some with T, in a replay or here.", false, false});
    view.footer = L"[L close]";
    return view;
  }
  // scroll so the cursor stays in the window
  int first = std::clamp(library.cursor - LIBRARY_ROWS / 2, 0, std::max(0, n - LIBRARY_ROWS));
  for (int i = first; i < std::min(n, first + LIBRARY_ROWS); ++i) {
    const Entry &e = library.entries[i];
    LibraryRow row;
    row.loaded = session.active && e.folder == session.sit.folder &&
                 (e.variant == session.sit.variant || (!library.picking && e.variants > 0));
    row.broken = !e.error.empty();
    std::string when = e.created.size() >= 16 ? e.created.substr(0, 10) + " " + e.created.substr(11, 5) : e.created;
    const std::string more = !library.picking && e.variants > 0 ? std::format("   +{} variant{}", e.variants, e.variants == 1 ? "" : "s") : "";
    row.text = row.broken ? widen(std::format("{}   (can't load: {})", e.name, e.error))
             : library.picking ? widen(std::format("{}{}   {} long", row.loaded ? "> " : "", e.name, seconds(e.lead_in + e.length)))
                               : widen(std::format("{}{}{}   {}", row.loaded ? "> " : "", e.name, more, when));
    view.rows.push_back(std::move(row));
  }
  view.cursor = library.cursor - first;
  if (library.picking) view.footer = std::format(L"{} / {}   [Up/Down choose   Enter load   Left back   L close]", library.cursor + 1, n);
  else
    view.footer = std::format(L"{} / {}   [Up/Down choose   {}Enter load or pick a variant   L close]", library.cursor + 1, n,
                              library.views.size() > 1 ? L"Left/Right deck   " : L"");
  return view;
}

// The loaded situation's files again, if any changed since it was loaded. True when the new version was loaded; false
// with error set when it couldn't be (the previous version stays), false with error empty when nothing changed.
static bool reloadFiles(std::wstring &error) {
  error.clear();
  std::error_code ec;
  auto newest = fs::last_write_time(session.sit.folder / "situation.json", ec);
  for (const auto &file : session.sit.files) {
    std::error_code ec2;
    const auto t = fs::last_write_time(session.sit.folder / file, ec2);
    if (!ec2) newest = std::max(newest, t);
  }
  if (ec || newest == session.sit.mtime) return false;
  Loaded fresh;
  std::string why;
  if (!loadFile(session.sit.folder, fresh, why, session.sit.you_slot, session.sit.variant)) {
    session.sit.mtime = newest; // don't try the same broken edit twice a second
    error = widen(why);
    return false;
  }
  const int reps = session.reps;
  session.sit = std::move(fresh);
  session.reps = reps;
  session.loaded_at = unixNow();
  return true;
}

std::wstring situation::reset() {
  if (!session.active) return L"No situation loaded (L opens the library)";
  if (session.stopped) session.stopped = false; // F9 after H: play it again
  else logRep("reset");
  // edited in the app or a text editor since it was loaded: read it again
  std::wstring reloaded;
  if (reloadFiles(reloaded)) reloaded = L"  (reloaded edits)";
  else if (!reloaded.empty()) reloaded = L"  (edit not loaded, playing the previous version: " + reloaded + L")";
  const std::wstring last = repSummary();
  const std::wstring error = startRep();
  if (!error.empty()) return error;
  return std::format(L"Rep {}{}{}", session.reps + (session.settling ? 1 : 0), reloaded, last.empty() ? L"" : L"   " + last);
}

std::wstring situation::stopOrClose() {
  if (!session.active) return L"";
  if (session.stopped) return close();
  event_log::discardRep();
  session.stopped = true;
  session.settling = false;
  reset_due = false;
  actionset::stopPlayback();
  restoreCounters();
  return L"Stopped: F9 plays it again, H closes it";
}

std::wstring situation::close() {
  if (!session.active) return L"";
  if (!session.stopped) logRep("closed");
  session.stopped = false;
  session.active = false;
  session.settling = false;
  reset_due = false;
  actionset::stopPlayback();
  restoreCounters();
  return L"Situation closed";
}

bool situation::active() { return session.active; }

void situation::stop() {
  event_log::discardRep();
  you_side_chosen = false;
  library.open = false;
  tag.active = false;
  reset_due = false;
  session.active = false;
  session.settling = false;
  session.counters.reset(); // leaving the battle: its settings object may be gone, so nothing is written back
  battle_state = nullptr;
  buffer.clear();
}

std::wstring situation::pollNotice() {
  std::wstring out;
  out.swap(pending_notice);
  return out;
}

std::wstring situation::statusLine() {
  if (tag.active && !buffer.empty()) {
    const std::wstring takeover = tag.takeover < 0 ? L"takeover at start" : std::format(L"takeover at +{}", tag.takeover - tag.frame);
    return std::format(L"TAG  {} / {}   {}   [I takeover here  T end]", buffer.back().frame - tag.frame, MAX_TAG_FRAMES, takeover);
  }
  if (session.active && session.stopped && getGameMode() == GAME_MODE_TRAINING) {
    return std::format(L"STOPPED   {}   [F9 play  L library  H close]", widen(session.sit.name));
  }
  if (session.active && getGameMode() == GAME_MODE_TRAINING) {
    const int f = actionset::framesSinceRebuild();
    const auto &sit = session.sit;
    std::wstring phase;
    if (session.settling) phase = L"WAIT";
    else if (f < 0) phase = L"";
    else if (!sit.takeover) phase = std::format(L"PLAYING {} / {}", f, sit.lead_in + sit.length);
    else if (f < sit.lead_in) phase = std::format(L"WATCH {}", sit.lead_in - f);
    else phase = std::format(L"GO {} / {}", f - sit.lead_in, sit.length);
    std::wstring line = std::format(L"{}   rep {}   {}   [F9 reset  L library  H stop]", phase, session.reps, widen(sit.name));
    if (session.drift_frame >= 0) line = session.drift_text + L"   " + line;
    if (session.dummy_guard) line = L"DUMMY GUARD ON: set Guard to None in training settings   " + line;
    return line;
  }
  return L"";
}
