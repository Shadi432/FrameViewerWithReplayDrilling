// Variants, stop / play again, and Play requests from the companion app. A variant (situation.json "variants") overrides
// the scripts, CPU settings, conditions, takeover frame and length; the library lists each variant under its
// situation; decks can name one ("path#id"). H stops without closing, F9 plays again, H again closes. play.json loads
// a situation (and variant) and answers in play_result.json.
#include "../../StriveFrameData/src/situation.cpp"
#include "../../StriveFrameData/src/eddie.cpp"
#include "../../StriveFrameData/src/training_settings.cpp"
#include "event_log_stub.h"
#include <cassert>
#include <iostream>

static std::vector<uint8_t> engine_mem(0x20000), p1(0x11000), p2(0x11000);
asw_engine *asw_engine::get() { return reinterpret_cast<asw_engine *>(engine_mem.data()); }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE game_mode = GAME_MODE_REPLAY;
GAME_MODE getGameMode() { return game_mode; }
int fake_f = 0;
RebuildSpec last_spec;
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { CameraState c; c.stage_mid = 0; return c; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &) { return true; }
std::wstring rebuild(const RebuildSpec &spec) { last_spec = spec; fake_f = 0; return L""; }
int framesSinceRebuild() { return fake_f; }
int positionShift() { return 0; }
bool fake_settled = true;
bool settled() { return fake_settled; }
std::wstring unsettledReason() { return fake_settled ? L"" : L"P2 busy (test)"; }
const std::vector<uint8_t> &rebuildSnapshot(int) { static std::vector<uint8_t> none; return none; }
void stopPlayback() {}
} // namespace actionset

std::string say(const std::wstring &w) { return std::string(w.begin(), w.end()); }

// loaded characters: P1 and P2 slots in the "game"
void setP(int c0, int c1) {
  void *a = p1.data(), *b = p2.data();
  std::memcpy(&engine_mem[0x8], &a, 8);
  std::memcpy(&engine_mem[0x198 + 0x8], &b, 8);
  p1[0x4E] = static_cast<uint8_t>(c0);
  p2[0x4E] = static_cast<uint8_t>(c1);
}

// a replay frame: P1 chara c0 (holds forward, taps S), P2 chara c1 (holds forward, taps P); different HP to tell apart
Frame mk(int i, int c0, int c1) {
  Frame f;
  f.frame = 1000 + i;
  f.round = 2;
  f.timer = 5940 - 600 - i; // 10 s into the round
  f.camera.recorded = f.camera.stage_recorded = true;
  for (int s = 0; s < 2; ++s) {
    auto &x = f.side[s];
    x.chara = s ? c1 : c0;
    x.facing = s;
    x.state = s ? (i >= 20 && i < 30 ? "P2Move" : "CmnActStand") : (i >= 25 ? "P1Move" : "CmnActStand");
    x.action_time = i;
    x.hp = s ? 300 : 400;
    x.pos_x = s ? 200000 : -200000;
    x.input = s ? (i % 7 == 0 ? 0x10 : 0x4) : (i % 5 == 0 ? 0x40 : 0x8);
  }
  return f;
}

fs::path tagOne(int c0, int c1) {
  buffer.clear();
  for (int i = 0; i < 61; ++i) buffer.push_back(mk(i, c0, c1));
  tag.active = true;
  tag.replay = true;
  tag.frame = 1010;
  tag.takeover = 1020;
  std::cerr << say(finishTag()) << "\n";
  return listMatchup(c0, c1).at(0);
}

jsonlite::Value json(const fs::path &dir) {
  jsonlite::Value v;
  std::string e;
  assert(jsonlite::Parser(readText(dir / "situation.json")).parse(v, e));
  return v;
}

void put(const fs::path &dir, jsonlite::Value &root) { writeText(dir / "situation.json", writeSituationJson(root)); }

jsonlite::Value parse(const std::string &text) {
  jsonlite::Value v;
  std::string e;
  assert(jsonlite::Parser(text).parse(v, e));
  return v;
}

std::vector<uint16_t> played(const fs::path &p) {
  eddie::Script s;
  std::string e;
  assert(eddie::parse(readText(p), s, e));
  return eddie::playFirst(s);
}

int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  std::string err;
  const fs::path dir = tagOne(0, 24);
  const std::string rel = dir.lexically_relative(libraryDir() / "situations").generic_string();

  // ---- 1. a variant: its own scripts, CPU setting, condition, takeover and length
  writeText(dir / "v1_p1_Sol.txt", "configs\\ggst.json\n[6] W30\n");
  writeText(dir / "v1_p2_Johnny.txt", "configs\\ggst.json\n[4] W40\n");
  jsonlite::Value root = json(dir);
  root.obj["variants"] = parse(R"([{"id": "v1", "name": "Block it", "frames_before_tag": 4, "length_frames": 25,
    "scripts": {"p1": {"file": "v1_p1_Sol.txt", "then": "idle"}, "p2": {"file": "v1_p2_Johnny.txt", "then": "crouch_block"}},
    "practise": {"p1": {"success": [{"event": "blocked", "attacker": "opponent"}]}}}])");
  put(dir, root);
  Loaded base, v1;
  assert(loadFile(dir, base, err, 0) || (std::cerr << err << "\n", false));
  assert(loadFile(dir, v1, err, 0, "v1") || (std::cerr << err << "\n", false));
  assert(base.variant.empty() && v1.variant == "v1");
  assert(v1.name == base.name + " - Block it" && v1.lead_in == 4 && v1.length == 25);
  assert(base.lead_in != 4 && base.length != 25);
  assert(v1.then_input == (DOWN | BACK) && base.then_input == 0);
  assert(v1.success.size() == 1 && base.success.empty());
  assert(v1.files[0] == "v1_p1_Sol.txt" && v1.lead == std::vector<uint16_t>(4, FWD));
  assert(!loadFile(dir, v1, err, 0, "nope") && err.find("no variant") != std::string::npos);
  std::cerr << "variant loads ok\n";

  // ---- 2. the library lists the recording, then its variant; a deck can name the variant
  game_mode = GAME_MODE_TRAINING;
  setP(0, 24);
  you_side = 0;
  you_side_chosen = true;
  fs::create_directories(libraryDir() / "decks");
  writeText(libraryDir() / "decks" / "d.json", "{\"name\": \"Drill\", \"situations\": [\"" + rel + "#v1\"]}\n");
  situation::toggleLibrary();
  assert(library.all.size() == 2 && library.all[0].variant.empty() && library.all[1].variant == "v1");
  assert(library.views.size() == 2 && library.views[1].items == std::vector<size_t>{1});
  // All shows the situation once; Enter lists the original and its variants; Left goes back; Enter loads
  assert(library.entries.size() == 1 && library.entries[0].variants == 1);
  assert(say(situation::libraryView().rows[0].text).find("+1 variant") != std::string::npos);
  situation::libraryKeys(false, false, false, false, true);
  assert(library.picking && library.entries.size() == 2 && !situation::active());
  assert(say(situation::libraryView().rows[0].text).find("Original") != std::string::npos &&
         say(situation::libraryView().rows[1].text).find("Block it") != std::string::npos);
  situation::libraryKeys(false, false, true, false, false);
  assert(!library.picking && library.entries.size() == 1);
  situation::libraryKeys(false, false, false, false, true);
  situation::libraryKeys(false, true, false, false, true); // down to the variant, Enter
  assert(situation::active() && session.sit.variant == "v1" && session.sit.lead_in == 4);
  // the deck holding the variant loads it straight away
  situation::toggleLibrary();
  situation::libraryKeys(false, false, false, true, false);
  assert(library.view == 1 && library.entries.size() == 1 && library.entries[0].variant == "v1");
  std::cerr << "library ok\n";

  // ---- 3. H stops (stays loaded, no auto reset), F9 plays it again, H twice closes
  std::string n = say(situation::stopOrClose());
  assert(n.find("Stopped") != std::string::npos && situation::active() && session.stopped);
  fake_f = 500;
  situation::afterFrame(nullptr);
  assert(!reset_due);
  assert(say(situation::statusLine()).find("STOPPED") != std::string::npos);
  n = say(situation::reset());
  assert(situation::active() && !session.stopped && fake_f == 0 && session.sit.variant == "v1");
  situation::stopOrClose();
  n = say(situation::stopOrClose());
  assert(n == "Situation closed" && !situation::active());
  std::cerr << "stop ok\n";

  // ---- 3b. a rep waits for both characters to settle (actionset::settled) before its rebuild
  {
    say(loadFolder(libraryDir() / "situations" / rel));
    assert(situation::active() && !session.settling);
    actionset::fake_settled = false;
    last_spec = {};
    fake_f = 123;
    say(situation::reset());
    assert(session.settling && last_spec.label.empty() && fake_f == 123); // nothing rebuilt yet
    assert(say(situation::statusLine()).find("WAIT") != std::string::npos);
    for (int i = 0; i < 5; ++i) { situation::afterFrame(nullptr); situation::beforeTick(); }
    assert(session.settling && last_spec.label.empty());
    actionset::fake_settled = true; // settled: the next frame lets the rep start
    situation::afterFrame(nullptr);
    situation::beforeTick();
    assert(!session.settling && !last_spec.label.empty() && fake_f == 0);
    // never settling: starts anyway after SETTLE_MAX frames
    actionset::fake_settled = false;
    last_spec = {};
    say(situation::reset());
    int frames = 0;
    while (session.settling && frames < 1000) { situation::afterFrame(nullptr); situation::beforeTick(); ++frames; }
    assert(!session.settling && !last_spec.label.empty() && frames == SETTLE_MAX);
    // H while waiting: stopped, no longer waiting
    say(situation::reset());
    assert(session.settling);
    situation::stopOrClose();
    assert(session.stopped && !session.settling);
    situation::close();
    actionset::fake_settled = true;
  }
  std::cerr << "settle ok\n";

  // ---- 3c. the dummy guarding on its own (its Guard setting on): the status line warns until it's off
  {
    say(loadFolder(libraryDir() / "situations" / rel));
    assert(say(situation::statusLine()).find("GUARD") == std::string::npos);
    p2[0x398 + 2] |= 0x80; // flags 0x398 |= 0x800000
    say(situation::reset());
    assert(say(situation::statusLine()).find("GUARD") == std::string::npos); // one of the two bits isn't enough
    p2[0x3A0 + 3] |= 0x02; // flags 0x3A0 |= 0x2000000
    say(situation::reset());
    assert(say(situation::statusLine()).find("DUMMY GUARD ON") != std::string::npos);
    p1[0x398 + 2] |= 0x80; p1[0x3A0 + 3] |= 0x02; p2[0x398 + 2] = 0; p2[0x3A0 + 3] = 0; // your side doesn't count
    say(situation::reset());
    assert(say(situation::statusLine()).find("GUARD") == std::string::npos);
    p1[0x398 + 2] = 0; p1[0x3A0 + 3] = 0;
    situation::close();
  }
  std::cerr << "guard warning ok\n";

  // ---- 3d. the dummy's counterattacks: off while the situation plays, back as they were on H and on closing
  {
    // fake memory laid out like the game's (training_settings.h): game state +0x11D8 -> object, +0x4F0 the key/value
    // list: keys 1-3, then 9-12, 18-21, 27-30, 36-39 (9*type + 0 is something else), then -1
    std::vector<uint8_t> gs(0x2000), obj(0x1000);
    void *o = obj.data();
    std::memcpy(&gs[0x11D8], &o, 8);
    auto *pairs = reinterpret_cast<int32_t *>(&obj[0x4F0]);
    int n = 0;
    for (int key : {1, 2, 3, 9, 10, 11, 12, 18, 19, 20, 21, 27, 28, 29, 30, 36, 37, 38, 39}) {
      pairs[2 * n] = key;
      pairs[2 * n + 1] = key == 9 ? 1 : 0;
      ++n;
    }
    pairs[2 * n] = -1;
    auto value = [&](int key) {
      for (int i = 0; pairs[2 * i] != -1; ++i)
        if (pairs[2 * i] == key) return pairs[2 * i + 1];
      return -99;
    };
    pairs[2 * 1 + 1] = 7;  // after block, slot 2: throw
    pairs[2 * 17 + 1] = 5; // after position reset, slot 2 (key 38)
    battle_state = gs.data();
    auto c = trainingsettings::readCounters(gs.data());
    assert(c && (*c)[1] == 7 && (*c)[13] == 5 && (*c)[0] == 0);

    say(loadFolder(libraryDir() / "situations" / rel));
    assert(value(2) == 0 && value(38) == 0 && value(9) == 1); // off; key 9 (not a slot) untouched
    say(situation::reset());                                   // later reps don't save the zeros over the real ones
    assert(value(2) == 0);
    situation::stopOrClose(); // H: back as they were
    assert(value(2) == 7 && value(38) == 5 && !session.counters);
    say(situation::reset()); // F9: off again
    assert(value(2) == 0 && value(38) == 0);
    situation::stopOrClose();
    situation::stopOrClose(); // H twice: closed, still as they were
    assert(value(2) == 7 && value(38) == 5 && !situation::active());
    say(loadFolder(libraryDir() / "situations" / rel));
    situation::close(); // closing while playing puts them back too
    assert(value(2) == 7 && value(38) == 5);
    // a missing key: nothing is read or written
    pairs[2 * 18] = -1; // the list ends before key 39
    assert(!trainingsettings::readCounters(gs.data()));
    say(loadFolder(libraryDir() / "situations" / rel));
    assert(value(2) == 7 && !session.counters);
    situation::close();
    pairs[2 * 18] = 39;
    // leaving the battle forgets them (nothing written into a battle that may be gone)
    say(loadFolder(libraryDir() / "situations" / rel));
    assert(value(2) == 0);
    situation::stop();
    assert(value(2) == 0 && !session.counters && !battle_state);
    pairs[2 * 1 + 1] = 7;
  }
  std::cerr << "counterattacks ok\n";

  // ---- 4. a Play request from the app loads the recording or a variant and answers
  auto request = [&](const std::string &variant, int64_t age) {
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    writeText(libraryDir() / "play.json", "{\"path\": \"" + rel + "\", \"variant\": \"" + variant + "\", \"time\": " + std::to_string(now - age) + "}\n");
    fs::last_write_time(libraryDir() / "play.json", fs::last_write_time(libraryDir() / "play.json") + std::chrono::seconds(age + 1));
    for (int i = 0; i < 30; ++i) situation::pollPlayRequest();
  };
  request("", 0);
  assert(situation::active() && session.sit.variant.empty());
  for (int i = 0; i < 120; ++i) situation::pollPlayRequest(); // a heartbeat every 2 s
  assert(readText(libraryDir() / "game_status.json").find("\"mode\": \"training\"") != std::string::npos);
  assert(readText(libraryDir() / "play_result.json").find(base.name) != std::string::npos);
  request("v1", 0);
  assert(session.sit.variant == "v1");
  // a saved edit to the loaded situation is picked up by itself, and the heartbeat says what's loaded and when
  {
    const fs::path f = dir / "v1_p2_Johnny.txt";
    writeText(f, "configs\\ggst.json\n[2] W40\n");
    fs::last_write_time(f, fs::last_write_time(f) + std::chrono::seconds(5));
    const int64_t before = session.loaded_at;
    session.loaded_at = 0;
    for (int i = 0; i < 30; ++i) situation::pollPlayRequest();
    assert(session.loaded_at > 0 && session.sit.then_input == (DOWN | BACK));
    const std::string hb = readText(libraryDir() / "game_status.json");
    assert(hb.find("\"loaded\": {\"path\": \"" + rel + "\", \"variant\": \"v1\"") != std::string::npos);
    (void)before;
    // stopped (H): the edit is loaded but nothing is rebuilt, and it stays stopped until F9
    situation::stopOrClose();
    fake_f = 77;
    last_spec = {};
    session.loaded_at = 0;
    writeText(f, "configs\\ggst.json\n[6] W40\n");
    fs::last_write_time(f, fs::last_write_time(f) + std::chrono::seconds(10));
    for (int i = 0; i < 30; ++i) situation::pollPlayRequest();
    assert(session.stopped && fake_f == 77 && last_spec.label.empty() && session.loaded_at > 0);
    // a broken edit while stopped: the previous version stays loaded, and it isn't retried every poll
    const std::string good = readText(dir / "situation.json");
    writeText(dir / "situation.json", "{ broken");
    fs::last_write_time(dir / "situation.json", fs::last_write_time(f) + std::chrono::seconds(10));
    session.loaded_at = 0;
    for (int i = 0; i < 60; ++i) situation::pollPlayRequest();
    assert(session.stopped && session.loaded_at == 0 && session.sit.variant == "v1" && last_spec.label.empty());
    writeText(dir / "situation.json", good);
    fs::last_write_time(dir / "situation.json", fs::last_write_time(f) + std::chrono::seconds(20));
  }
  situation::close();
  request("", 60); // too old: sent before the game got to training
  assert(!situation::active());
  std::cerr << "play requests ok\n";

  // ---- 5. a situation made from scratch in the app (no recording, no context, no camera) loads and plays
  {
    const fs::path src = "../scratch";
    const fs::path to = libraryDir() / "situations" / "Johnny" / "Elphelt" / "20261218_200910_20ae84";
    fs::create_directories(to);
    for (const auto &f : fs::directory_iterator(src)) fs::copy_file(f.path(), to / f.path().filename(), fs::copy_options::overwrite_existing);
    Loaded l;
    assert(loadFile(to, l, err, 0) || (std::cerr << err << "\n", false));
    assert(l.rec_you.empty() && l.context.empty() && !l.spec.camera.recorded && l.lead_in == 0 && l.length == 120);
    assert(l.spec.side[0].pos_x == -300000 && l.spec.side[0].facing == 0 && l.spec.side[1].facing == 1 && l.spec.side[1].tension == 5000);
    setP(24, 25);
    you_side = 0;
    assert(say(loadFolder(to)).find("Johnny vs Elphelt - new") != std::string::npos && situation::active());
    situation::close();
  }
  std::cerr << "scratch ok\n";
  return 0;
}
