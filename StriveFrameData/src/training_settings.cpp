// See training_settings.h. No game or UE4SS headers, so the desk tests compile it against fake memory.
#include "training_settings.h"

#include <cstdint>
#include <cstring>
#ifdef _MSC_VER
#include <excpt.h> // EXCEPTION_EXECUTE_HANDLER for guarded's __except
#endif

namespace {

constexpr size_t SETTINGS_PTR = 0x11D8; // in the battle game state object
constexpr size_t PAIRS = 0x4F0;         // in the settings object
constexpr int MAX_PAIRS = 64;           // the list held 19 pairs, then key -1

struct Pair {
  int32_t key, value;
};

// memcpy that returns false instead of crashing on unreadable memory
bool guarded(void *dst, const void *src, size_t n) {
  if (!dst || !src) return false;
#ifdef _MSC_VER
  __try {
    memcpy(dst, src, n);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
#else
  memcpy(dst, src, n);
  return true;
#endif
}

// the list's address, and where each counterattack slot's pair sits in it; false if any key is missing
bool locate(const void *game_state, Pair *&list, std::array<int, trainingsettings::COUNTER_TYPES * trainingsettings::COUNTER_SLOTS> &at) {
  char *object = nullptr;
  if (!game_state || !guarded(&object, static_cast<const char *>(game_state) + SETTINGS_PTR, sizeof object)) return false;
  Pair pairs[MAX_PAIRS];
  if (!object || !guarded(pairs, object + PAIRS, sizeof pairs)) return false;
  at.fill(-1);
  for (int i = 0; i < MAX_PAIRS && pairs[i].key != -1; ++i) {
    const int type = pairs[i].key / 9, slot = pairs[i].key % 9 - 1;
    if (type < trainingsettings::COUNTER_TYPES && slot >= 0 && slot < trainingsettings::COUNTER_SLOTS)
      at[type * trainingsettings::COUNTER_SLOTS + slot] = i;
  }
  for (int i : at)
    if (i < 0) return false;
  list = reinterpret_cast<Pair *>(object + PAIRS);
  return true;
}

} // namespace

std::optional<trainingsettings::Counters> trainingsettings::readCounters(const void *game_state) {
  Pair *list = nullptr;
  std::array<int, COUNTER_TYPES * COUNTER_SLOTS> at{};
  if (!locate(game_state, list, at)) return std::nullopt;
  Counters out{};
  for (size_t i = 0; i < out.size(); ++i) out[i] = list[at[i]].value;
  return out;
}

bool trainingsettings::writeCounters(void *game_state, const Counters &values) {
  Pair *list = nullptr;
  std::array<int, COUNTER_TYPES * COUNTER_SLOTS> at{};
  if (!locate(game_state, list, at)) return false;
  for (size_t i = 0; i < values.size(); ++i) list[at[i]].value = values[i];
  return true;
}
