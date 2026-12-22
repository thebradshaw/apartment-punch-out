#pragma once
#include "core/nes.h"

namespace apo {

// Buttons and memory changes for one frame: taps through menus, throws
// punches, and forces each fight to end one way so every screen is visited.
struct Script {
  int opponent = -1;
  char mode = 'a';  // win, lose, alternate
  int fights = 0, quiet = 0;
  uint8_t phase = 0;

  uint8_t step(Nes& nes, int f) {
    const uint8_t* r = nes.ram();
    const bool ring = r[0] == 1;
    if (phase == 1 && r[0] != 0x40 && !ring) fights++;
    phase = r[0];
    if (!ring) quiet = f;
    if (opponent >= 0 && f < 1100) nes.poke(1, uint8_t(opponent));
    if (ring && f - quiet > 600 && r[5] == 0) {
      const bool win = mode == 'w' || (mode == 'a' && fights % 2 == 0);
      nes.poke(0x323, 2);
      if (win) { nes.poke(0x398, 1); nes.poke(0x399, 1); nes.poke(0x391, 96); nes.poke(0x3CA, 2); }
      else if (r[0x391] > 2) for (int k = 0x391; k < 0x394; ++k) nes.poke(uint16_t(k), 2);
    }
    uint8_t in = 0;
    if (ring) {
      // Punches, blocks, dodges and ducks in a fixed but irregular order.
      static const uint8_t kMoves[] = {kA, 0, kB, kLeft, uint8_t(kA | kUp), 0, kRight, kDown, uint8_t(kB | kUp), 0, kStart, kDown, 0};
      in = kMoves[(f / 7 * 5 + f / 91) % 13];
      if (in == kStart && (f / 7) % 3) in = 0;
    }
    if (f % 120 < 6) in |= kStart;
    return in;
  }
};

}  // namespace apo
