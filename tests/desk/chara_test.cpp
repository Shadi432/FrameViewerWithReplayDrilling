// Characters' own values (chara_state.h): Happy Chaos's bullets and focus read from and written to his object; other
// characters have none.
#include "../../StriveFrameData/src/chara_state.cpp"
#include "../../StriveFrameData/src/chara/happy_chaos.cpp"

#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

int main() {
  std::vector<char> chaos(0x11000), other(0x11000);
  const int bullets = 4, focus = 7300;
  std::memcpy(&chaos[0xC994], &bullets, 4);
  std::memcpy(&chaos[0xC970], &focus, 4);
  const auto v = charastate::read(happychaos::CHARA_ID, chaos.data());
  assert(v.size() == 2 && v.at("bullets") == 4 && v.at("focus") == 7300);
  assert(charastate::read(24, other.data()).empty()); // Johnny: nothing of his own yet
  assert(charastate::read(happychaos::CHARA_ID, nullptr).empty());

  charastate::apply(happychaos::CHARA_ID, other.data(), {{"bullets", 6}, {"unknown", 9}}); // names it doesn't know: ignored
  int b = 0, f = -1;
  std::memcpy(&b, &other[0xC994], 4);
  std::memcpy(&f, &other[0xC970], 4);
  assert(b == 6 && f == 0);
  charastate::apply(24, chaos.data(), {{"bullets", 1}}); // not Chaos: untouched
  std::memcpy(&b, &chaos[0xC994], 4);
  assert(b == 4);
  std::cout << "chara values ok\n";
}
