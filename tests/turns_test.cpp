// Checks the two-player turn rules against a made-up career record.
#include <cstdio>

#include "app/turns.h"

using namespace apo;

namespace {
int failures = 0;

// Plays a string of results: W win, L loss, K a pass key setting the record
// from the menus, N a new career. Returns whose turn it is after each one.
void check(PlayerMode mode, const char* results, const char* want) {
  uint8_t ram[0x800] = {};
  TurnTracker t;
  t.start(mode);
  t.update(ram);
  for (int i = 0; results[i]; ++i) {
    auto add = [&](int at) { if (++ram[at + 1] == 10) { ram[at + 1] = 0; ++ram[at]; } };
    ram[0] = 1;  // the round is on
    t.update(ram);
    switch (results[i]) {
      case 'W': ram[0] = 0xFC; t.update(ram); add(0x170); break;
      case 'L': ram[0] = 0xFD; t.update(ram); add(0x172); break;
      case 'K': ram[0] = 0; t.update(ram); add(0x170); break;
      case 'N': ram[0] = 0; ram[0x170] = ram[0x171] = ram[0x172] = ram[0x173] = 0; break;
    }
    t.update(ram);
    t.update(ram);  // the record staying put must not count again
    const bool changed = want[i] != (i ? want[i - 1] : '1');
    if (results[i] != 'N' && t.just_switched() != changed) {
      std::printf("mode %d, %s: wrong switch message after result %d\n", int(mode), results, i + 1);
      ++failures;
    }
    if (t.player() != want[i] - '1') {
      std::printf("mode %d, %s: after result %d expected player %c, got %d\n", int(mode), results, i + 1,
                  want[i], t.player() + 1);
      ++failures;
    }
  }
}
}  // namespace

int main() {
  check(PlayerMode::Single, "WLWL", "1111");
  check(PlayerMode::SwapEveryFight, "WLWWL", "21212");
  check(PlayerMode::SwapOnLoss, "WWLWLW", "112211");
  check(PlayerMode::SwapEveryFight, "WWWWWWWWWWW", "21212121212");  // past 10 wins
  check(PlayerMode::SwapEveryFight, "KWN", "121");
  std::printf(failures ? "turn rules FAILED\n" : "turn rules OK\n");
  return failures != 0;
}
