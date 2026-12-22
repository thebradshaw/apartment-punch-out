// Plays a scripted career twice, side by side: interpreted and with the
// recompiled module. After every frame the whole machine must match exactly:
// memory, registers, cycle count, picture and sound.
// Usage: apo_native_test <rom> <module> [frames] [first opponent, -1 = as is] [w|l|a]
//        apo_native_test --trace <rom> <out.txt> [frames] [opponent] [w|l|a]
// The second form records every jump target reached, for apo_recomp --trace.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <string>

#include "core/nes.h"

using namespace apo;

namespace {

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

bool same(Nes& a, Nes& b, std::string& what) {
  auto diff = [&](bool d, const char* n) { if (d) what += std::string(" ") + n; };
  diff(std::memcmp(a.ram(), b.ram(), 0x800) != 0, "memory");
  const Cpu6502 &p = a.cpu(), &q = b.cpu();
  diff(p.pc != q.pc || p.a != q.a || p.x != q.x || p.y != q.y || p.sp != q.sp || p.p != q.p, "registers");
  diff(p.cycles != q.cycles, "cycles");
  diff(std::memcmp(a.ppu().frame(), b.ppu().frame(), 256 * 240) != 0, "picture");
  std::vector<float> x, y;
  a.take_audio(x);
  b.take_audio(y);
  diff(x != y, "sound");
  return what.empty();
}

int trace(int argc, char** argv, int frames, Script s) {
  if (argc < 4) return 2;
  Nes nes;
  std::string err;
  if (!nes.load(argv[2], err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  std::set<std::pair<int, int>> seen;
  nes.on_jump = [&](int bank, uint16_t pc) { seen.insert({bank, pc}); };
  for (int f = 1; f <= frames; ++f) { nes.set_buttons(0, s.step(nes, f)); nes.run_frame(); nes.discard_audio(); }
  std::ofstream out(argv[3], std::ios::app);
  char b[32];
  for (auto& [bank, pc] : seen) { std::snprintf(b, sizeof b, "%02x %04x\n", bank, pc); out << b; }
  std::printf("%zu jump targets\n", seen.size());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  const int o = !std::strcmp(argv[1], "--trace") ? 1 : 0;
  const int frames = argc > 3 + o ? std::atoi(argv[3 + o]) : 6000;
  Script s;
  if (argc > 4 + o) s.opponent = std::atoi(argv[4 + o]);
  if (argc > 5 + o) s.mode = argv[5 + o][0];
  if (o) return trace(argc, argv, frames, s);

  Nes a, b;
  std::string err;
  if (!a.load(argv[1], err) || !b.load(argv[1], err) || !b.use_native(argv[2], err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  Script t = s;
  double ta = 0, tb = 0;
  auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
  for (int f = 1; f <= frames; ++f) {
    a.set_buttons(0, s.step(a, f));
    b.set_buttons(0, t.step(b, f));
    const double t0 = now();
    a.run_frame();
    const double t1 = now();
    b.run_frame();
    tb += now() - t1;
    ta += t1 - t0;
    std::string what;
    if (!same(a, b, what)) {
      std::printf("MISMATCH at frame %d:%s\n", f, what.c_str());
      return 1;
    }
  }
  std::printf("%d frames identical, %d fights. Native code ran %.2f%% of cycles. ms per frame: %.3f interpreted, %.3f native\n",
              frames, s.fights, 100.0 * double(b.native_cycles()) / double(b.cpu().cycles), ta / frames, tb / frames);
  return 0;
}
