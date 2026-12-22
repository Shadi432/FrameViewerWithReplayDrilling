// See chara/happy_chaos.h.
#include "chara/happy_chaos.h"

#include <cstddef>
#include <cstring>

namespace {

struct Field {
  const char *name;
  size_t offset;
};
constexpr Field FIELDS[] = {{"bullets", 0xC994}, {"focus", 0xC970}};

} // namespace

charastate::Values happychaos::read(const void *player) {
  charastate::Values out;
  for (const Field &f : FIELDS) {
    int v = 0;
    std::memcpy(&v, static_cast<const char *>(player) + f.offset, sizeof v);
    out[f.name] = v;
  }
  return out;
}

void happychaos::apply(void *player, const charastate::Values &values) {
  for (const Field &f : FIELDS) {
    const auto it = values.find(f.name);
    if (it != values.end()) std::memcpy(static_cast<char *>(player) + f.offset, &it->second, sizeof it->second);
  }
}
