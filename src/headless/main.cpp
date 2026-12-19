// Headless runner: boots a ROM, runs N frames with optional scripted input,
// prints a per-frame checksum and writes screenshots as PPM files.
// Usage: apo_headless <rom> [frames=600] [shot_every=0] [out_prefix=shot] [audio.wav] [state.apostate]
// With a state file, the run starts from that moment and no buttons are pressed.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/nes.h"
#include "core/palette.h"

using namespace apo;

static void write_ppm(const std::string& path, const uint8_t* idx) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return;
  std::fprintf(f, "P6\n256 240\n255\n");
  for (int i = 0; i < 256 * 240; ++i) {
    uint32_t c = kNesPalette[idx[i] & 63];
    uint8_t rgb[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)};
    std::fwrite(rgb, 1, 3, f);
  }
  std::fclose(f);
}

static void write_wav(const std::string& path, const std::vector<float>& pcm, int rate) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return;
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  uint32_t bytes = uint32_t(pcm.size() * 2);
  std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
  u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
  std::fwrite("data", 1, 4, f); u32(bytes);
  for (float s : pcm) {
    float c = s * 2.0f; if (c > 1) c = 1; if (c < -1) c = -1;
    int16_t v = int16_t(c * 32767);
    std::fwrite(&v, 2, 1, f);
  }
  std::fclose(f);
}

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <rom> [frames] [shot_every] [out_prefix]\n", argv[0]);
    return 2;
  }
  int frames = argc > 2 ? std::atoi(argv[2]) : 600;
  int every = argc > 3 ? std::atoi(argv[3]) : 0;
  std::string prefix = argc > 4 ? argv[4] : "shot";
  std::string wav = argc > 5 ? argv[5] : "";
  std::vector<float> pcm;
  const bool from_state = argc > 6;

  Nes nes;
  std::string err;
  if (!nes.load(argv[1], err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
  std::printf("ROM: %s (mapper %d, sha1 %s)\n", version_name(nes.cart().version), nes.cart().mapper,
              nes.cart().sha1.c_str());

  if (from_state && !nes.load_file(argv[6], err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
  for (int f = 1; f <= frames; ++f) {
    // Tap Start periodically to move through title and menus.
    nes.set_buttons(0, from_state ? 0 : ((f % 120) < 6 ? kStart : 0));
    nes.run_frame();
    nes.take_audio(pcm);
    if (nes.cpu().jammed) {
      std::printf("CPU stopped on unknown opcode $%02X at $%04X (frame %d)\n", nes.cpu().last_opcode,
                  nes.cpu().pc, f);
      return 1;
    }
    if (every > 0 && f % every == 0)
      write_ppm(prefix + "_" + std::to_string(f) + ".ppm", nes.ppu().frame());
  }
  if (!wav.empty()) write_wav(wav, pcm, 48000);
  double peak = 0;
  for (float v : pcm) peak = std::max(peak, double(v < 0 ? -v : v));
  std::printf("Audio: %zu samples, peak %.3f\n", pcm.size(), peak);
  std::printf("Ran %d frames, CPU cycles %llu\n", frames, (unsigned long long)nes.cpu().cycles);
  return 0;
}
