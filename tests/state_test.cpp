// Checks that save/load reproduces the machine exactly, which run-ahead
// depends on. Usage: apo_state_test <rom>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/nes.h"

using namespace apo;

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  Nes nes;
  std::string err;
  if (!nes.load(argv[1], err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  Nes::Snapshot snap;
  static uint8_t a[256 * 240], b[256 * 240];
  for (int f = 0; f < 1500; ++f) {
    uint8_t in = (f % 120) < 6 ? kStart : uint8_t((f * 37) & (kA | kB | kLeft | kRight | kUp));
    nes.set_buttons(0, in);
    if (f % 50 == 49) {
      nes.save(snap);
      nes.run_frame();
      std::memcpy(a, nes.ppu().frame(), sizeof a);
      nes.load(snap);
      nes.run_frame();
      std::memcpy(b, nes.ppu().frame(), sizeof b);
      if (std::memcmp(a, b, sizeof a) != 0) { std::printf("MISMATCH at frame %d\n", f); return 1; }
    } else {
      nes.run_frame();
    }
  }
  // File round trip: save, run 120 frames, load, run again; pictures must match.
  const char* path = "apo_state_test.apostate";
  if (!nes.save_file(path, err)) { std::printf("save_file failed: %s\n", err.c_str()); return 1; }
  for (int f = 0; f < 120; ++f) { nes.set_buttons(0, uint8_t(f * 13)); nes.run_frame(); }
  std::memcpy(a, nes.ppu().frame(), sizeof a);
  if (!nes.load_file(path, err)) { std::printf("load_file failed: %s\n", err.c_str()); return 1; }
  for (int f = 0; f < 120; ++f) { nes.set_buttons(0, uint8_t(f * 13)); nes.run_frame(); }
  std::memcpy(b, nes.ppu().frame(), sizeof b);
  std::remove(path);
  if (std::memcmp(a, b, sizeof a) != 0) { std::printf("MISMATCH after state file load\n"); return 1; }
  std::printf("save/load OK (memory and file)\n");
  return 0;
}
