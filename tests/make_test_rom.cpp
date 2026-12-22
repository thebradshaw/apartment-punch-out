// Writes a small home-made cartridge for testing the recompiler without any
// game data: random routines that cover every official opcode, called in a
// loop with NMIs on. Usage: apo_make_test_rom <out.nes> [seed]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
std::vector<uint8_t> prg(0x20000, 0);
int at = 0xA000;  // code lives in the fixed banks
std::mt19937 rng;

int pick(int n) { return int(rng() % unsigned(n)); }
void put(int addr, int v) { prg[size_t(0x20000 - 0x6000 + (addr - 0xA000))] = uint8_t(v); }
void op(int a) { put(at++, a); }
void op(int a, int b) { op(a); op(b); }
void op16(int a, int w) { op(a); op(w & 255); op(w >> 8); }

// Reads can be from anywhere harmless, including the picture chip.
int read_addr() {
  switch (pick(6)) {
    case 0: return 0x2002;
    case 1: return 0x8000 + pick(0x1F00);
    case 2: return 0xE000 + pick(0x1000);
    default: return 0x200 + pick(0x500);
  }
}
// $2006/$2007 (picture memory), sound, sprite copy, graphics banks and the
// data bank at $8000, or plain memory.
int write_addr() {
  static const int hw[] = {0x2005, 0x2006, 0x2007, 0x4000, 0x4002, 0x4003, 0x400A, 0x4010, 0x4012, 0x4013, 0x4015, 0x4014, 0xA000, 0xB000, 0xD000, 0x6010};
  return pick(5) ? 0x200 + pick(0x500) : hw[pick(16)];
}

void random_insn() {
  static const int alu[] = {0x00, 0x20, 0x40, 0x60, 0xA0, 0xC0, 0xE0};
  static const int simple[] = {0xAA, 0xA8, 0x8A, 0x98, 0xBA, 0xE8, 0xC8, 0xCA, 0x88, 0x18, 0x38, 0xB8, 0xD8, 0xF8, 0x78, 0x58, 0xEA, 0x0A, 0x2A, 0x4A, 0x6A};
  const int b = alu[pick(7)], zp = pick(0xE0);
  switch (pick(16)) {
    case 0: op(b + 0x09, pick(256)); break;
    case 1: op(b + 0x05, zp); break;
    case 2: op(b + 0x15, zp); break;
    case 3: op16(b + 0x0D, read_addr()); break;
    case 4: op16(b + (pick(2) ? 0x1D : 0x19), pick(2) ? 0x8000 + pick(0x1F00) : 0x200 + pick(0x500)); break;
    case 5: op(0xA2, 2 * pick(3)); op(b + 0x01, 0xF0); break;
    case 6: op(b + 0x11, 0xF0 + 2 * pick(3)); break;
    case 7: {  // stores
      switch (pick(7)) {
        case 0: op(0x85 + pick(2), zp); break;
        case 1: op(0x84, zp); break;
        case 2: op(0xA2, pick(16)); op(pick(2) ? 0x95 : 0x94, pick(0xD0)); break;
        case 3: op(0xA0, pick(16)); op(0x96, pick(0xD0)); break;
        case 4: op16(pick(2) ? 0x9D : 0x99, 0x200 + pick(0x500)); break;
        case 5: op(0xA0, pick(256)); op(0x91, 0xF0 + 2 * pick(4)); break;
        case 6: op(0xA2, 2 * pick(4)); op(0x81, 0xF0); break;
      }
      break;
    }
    case 8: { static const int st[] = {0x8D, 0x8E, 0x8C}; op16(st[pick(3)], write_addr()); break; }
    case 9: { static const int rmw[] = {0xE6, 0xC6, 0x06, 0x26, 0x46, 0x66}; op(rmw[pick(6)], zp); break; }
    case 10: { static const int rmw[] = {0xEE, 0xCE, 0x0E, 0x2E, 0x4E, 0x6E, 0xFE, 0xDE, 0x1E, 0x3E, 0x5E, 0x7E}; op16(rmw[pick(12)], 0x200 + pick(0x500)); break; }
    case 11: { static const int rmw[] = {0xF6, 0xD6, 0x16, 0x36, 0x56, 0x76}; op(0xA2, pick(16)); op(rmw[pick(6)], pick(0xD0)); break; }
    case 12: { static const int ld[] = {0xA6, 0xB6, 0xA4, 0xB4, 0xE4, 0xC4, 0x24}; op(ld[pick(7)], zp); break; }
    case 13: { static const int ld[] = {0xAE, 0xAC, 0xEC, 0xCC, 0x2C, 0xBE, 0xBC}; op16(ld[pick(7)], read_addr()); break; }
    case 14: { static const int im[] = {0xA2, 0xA0, 0xE0, 0xC0}; op(im[pick(4)], pick(256)); break; }
    default: op(simple[pick(21)]); break;
  }
}

int routine() {
  const int start = at;
  op(pick(2) ? 0x48 : 0x08);
  const int pull = prg[size_t(0x20000 - 0x6000 + (start - 0xA000))] == 0x48 ? 0x68 : 0x28;
  for (int k = 0; k < 6; ++k) {
    static const int br[] = {0x10, 0x30, 0x50, 0x70, 0x90, 0xB0, 0xD0, 0xF0};
    op(br[pick(8)], 0);
    const int from = at;
    for (int i = 0; i < 6; ++i) random_insn();
    put(from - 1, at - from);
  }
  op(pull);
  op(0x60);
  return start;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  rng.seed(argc > 2 ? unsigned(std::atoi(argv[2])) : 1u);
  for (size_t i = 0; i < 0x1A000; ++i) prg[i] = uint8_t(rng());  // data banks
  std::vector<int> subs;
  while (at < 0xDE00) subs.push_back(routine());

  const int nmi = at;
  op(0x48); op(0xE6, 0xEF); op16(0x2C, 0x2002); op(0x68); op(0x40);

  const int reset = at;
  op(0x78); op(0xA2, 0xFF); op(0x9A);
  // Pointers for the indirect modes: memory, memory, ROM, picture memory port.
  static const int ptr[] = {0x0300, 0x04C0, 0x9000, 0x6100};
  for (int i = 0; i < 4; ++i) { op(0xA9, ptr[i] & 255); op(0x85, 0xF0 + 2 * i); op(0xA9, ptr[i] >> 8); op(0x85, 0xF1 + 2 * i); }
  op(0xA9, 0x90); op16(0x8D, 0x2000);
  op(0xA9, 0x1E); op16(0x8D, 0x2001);
  // Call through a table: LDA lo / PHA would hide the targets, so use JMP (ind).
  const int loop = at;
  for (int s : subs) op16(0x20, s);
  op(0xA9, (at + 13) & 255); const int fix = at - 1; op(0x85, 0xF8); op(0xA9, 0); const int fix2 = at - 1; op(0x85, 0xF9);
  op16(0x6C, 0x00F8);
  put(fix, at & 255); put(fix2, at >> 8);
  op16(0x4C, loop);

  put(0xFFFA, nmi & 255); put(0xFFFB, nmi >> 8);
  put(0xFFFC, reset & 255); put(0xFFFD, reset >> 8);
  put(0xFFFE, nmi & 255); put(0xFFFF, nmi >> 8);

  FILE* f = std::fopen(argv[1], "wb");
  if (!f) return 1;
  const uint8_t head[16] = {'N', 'E', 'S', 0x1A, 8, 16, 0x90, 0};
  std::fwrite(head, 1, 16, f);
  std::fwrite(prg.data(), 1, prg.size(), f);
  std::vector<uint8_t> chr(0x20000);
  for (auto& c : chr) c = uint8_t(rng());
  std::fwrite(chr.data(), 1, chr.size(), f);
  std::fclose(f);
  return 0;
}
