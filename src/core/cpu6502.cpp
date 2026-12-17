#include "core/cpu6502.h"

namespace apo {

void Cpu6502::reset() {
  sp = 0xFD;
  p = I | U;
  pc = rd16(0xFFFC);
  cycles = 7;
  jammed = false;
}

void Cpu6502::interrupt(uint16_t vec, bool brk) {
  push(pc >> 8);
  push(pc & 0xFF);
  push((p | U | (brk ? B : 0)) & uint8_t(brk ? 0xFF : ~B));
  p |= I;
  pc = rd16(vec);
}

int Cpu6502::step() {
  if (jammed) return 1;
  if (nmi_pending_) {
    nmi_pending_ = false;
    interrupt(0xFFFA, false);
    cycles += 7;
    return 7;
  }

  const uint8_t op = rd(pc++);
  last_opcode = op;
  int cyc = 2;
  uint16_t addr = 0;
  bool page_cross = false;

  // Addressing helpers.
  auto imm = [&] { addr = pc++; };
  auto zp = [&] { addr = rd(pc++); };
  auto zpx = [&] { addr = uint8_t(rd(pc++) + x); };
  auto zpy = [&] { addr = uint8_t(rd(pc++) + y); };
  auto abs_ = [&] { addr = rd16(pc); pc += 2; };
  auto absx = [&] { uint16_t b = rd16(pc); pc += 2; addr = b + x; page_cross = (b ^ addr) & 0xFF00; };
  auto absy = [&] { uint16_t b = rd16(pc); pc += 2; addr = b + y; page_cross = (b ^ addr) & 0xFF00; };
  auto indx = [&] { uint8_t z = rd(pc++) + x; addr = uint16_t(rd(z) | (rd(uint8_t(z + 1)) << 8)); };
  auto indy = [&] {
    uint8_t z = rd(pc++);
    uint16_t b = uint16_t(rd(z) | (rd(uint8_t(z + 1)) << 8));
    addr = b + y;
    page_cross = (b ^ addr) & 0xFF00;
  };

  auto adc = [&](uint8_t m) {
    unsigned s = a + m + (p & C);
    p = (p & ~(C | V)) | (s > 0xFF ? C : 0) | ((~(a ^ m) & (a ^ s) & 0x80) ? V : 0);
    a = uint8_t(s);
    setzn(a);
  };
  auto cmp = [&](uint8_t r, uint8_t m) {
    p = (p & ~C) | (r >= m ? C : 0);
    setzn(uint8_t(r - m));
  };
  auto branch = [&](bool cond) {
    int8_t off = int8_t(rd(pc++));
    if (cond) {
      uint16_t t = uint16_t(pc + off);
      cyc += ((t ^ pc) & 0xFF00) ? 2 : 1;
      pc = t;
    }
  };
  auto asl = [&](uint8_t v) { p = (p & ~C) | (v >> 7); v <<= 1; setzn(v); return v; };
  auto lsr = [&](uint8_t v) { p = (p & ~C) | (v & 1); v >>= 1; setzn(v); return v; };
  auto rol_ = [&](uint8_t v) { uint8_t c = p & C; p = (p & ~C) | (v >> 7); v = uint8_t(v << 1) | c; setzn(v); return v; };
  auto ror_ = [&](uint8_t v) { uint8_t c = p & C; p = (p & ~C) | (v & 1); v = uint8_t(v >> 1) | uint8_t(c << 7); setzn(v); return v; };
  auto rmw = [&](auto fn) { uint8_t v = rd(addr); wr(addr, v); wr(addr, fn(v)); };

  // Group helpers: addressing mode by low bits for the regular opcode columns.
  switch (op) {
    // ---- Loads / stores
    case 0xA9: imm(); a = rd(addr); setzn(a); break;
    case 0xA5: zp(); a = rd(addr); setzn(a); cyc = 3; break;
    case 0xB5: zpx(); a = rd(addr); setzn(a); cyc = 4; break;
    case 0xAD: abs_(); a = rd(addr); setzn(a); cyc = 4; break;
    case 0xBD: absx(); a = rd(addr); setzn(a); cyc = 4 + page_cross; break;
    case 0xB9: absy(); a = rd(addr); setzn(a); cyc = 4 + page_cross; break;
    case 0xA1: indx(); a = rd(addr); setzn(a); cyc = 6; break;
    case 0xB1: indy(); a = rd(addr); setzn(a); cyc = 5 + page_cross; break;
    case 0xA2: imm(); x = rd(addr); setzn(x); break;
    case 0xA6: zp(); x = rd(addr); setzn(x); cyc = 3; break;
    case 0xB6: zpy(); x = rd(addr); setzn(x); cyc = 4; break;
    case 0xAE: abs_(); x = rd(addr); setzn(x); cyc = 4; break;
    case 0xBE: absy(); x = rd(addr); setzn(x); cyc = 4 + page_cross; break;
    case 0xA0: imm(); y = rd(addr); setzn(y); break;
    case 0xA4: zp(); y = rd(addr); setzn(y); cyc = 3; break;
    case 0xB4: zpx(); y = rd(addr); setzn(y); cyc = 4; break;
    case 0xAC: abs_(); y = rd(addr); setzn(y); cyc = 4; break;
    case 0xBC: absx(); y = rd(addr); setzn(y); cyc = 4 + page_cross; break;
    case 0x85: zp(); wr(addr, a); cyc = 3; break;
    case 0x95: zpx(); wr(addr, a); cyc = 4; break;
    case 0x8D: abs_(); wr(addr, a); cyc = 4; break;
    case 0x9D: absx(); wr(addr, a); cyc = 5; break;
    case 0x99: absy(); wr(addr, a); cyc = 5; break;
    case 0x81: indx(); wr(addr, a); cyc = 6; break;
    case 0x91: indy(); wr(addr, a); cyc = 6; break;
    case 0x86: zp(); wr(addr, x); cyc = 3; break;
    case 0x96: zpy(); wr(addr, x); cyc = 4; break;
    case 0x8E: abs_(); wr(addr, x); cyc = 4; break;
    case 0x84: zp(); wr(addr, y); cyc = 3; break;
    case 0x94: zpx(); wr(addr, y); cyc = 4; break;
    case 0x8C: abs_(); wr(addr, y); cyc = 4; break;

    // ---- Transfers
    case 0xAA: x = a; setzn(x); break;
    case 0xA8: y = a; setzn(y); break;
    case 0x8A: a = x; setzn(a); break;
    case 0x98: a = y; setzn(a); break;
    case 0xBA: x = sp; setzn(x); break;
    case 0x9A: sp = x; break;

    // ---- Stack
    case 0x48: push(a); cyc = 3; break;
    case 0x08: push(p | B | U); cyc = 3; break;
    case 0x68: a = pop(); setzn(a); cyc = 4; break;
    case 0x28: p = (pop() & ~B) | U; cyc = 4; break;

    // ---- Logic / arithmetic (ORA AND EOR ADC CMP SBC)
#define ALU(base, expr)                                                    \
  case base + 0x09: imm(); { uint8_t m = rd(addr); expr; } break;          \
  case base + 0x05: zp(); { uint8_t m = rd(addr); expr; } cyc = 3; break;  \
  case base + 0x15: zpx(); { uint8_t m = rd(addr); expr; } cyc = 4; break; \
  case base + 0x0D: abs_(); { uint8_t m = rd(addr); expr; } cyc = 4; break;\
  case base + 0x1D: absx(); { uint8_t m = rd(addr); expr; } cyc = 4 + page_cross; break; \
  case base + 0x19: absy(); { uint8_t m = rd(addr); expr; } cyc = 4 + page_cross; break; \
  case base + 0x01: indx(); { uint8_t m = rd(addr); expr; } cyc = 6; break;\
  case base + 0x11: indy(); { uint8_t m = rd(addr); expr; } cyc = 5 + page_cross; break;
    ALU(0x00, a |= m; setzn(a))
    ALU(0x20, a &= m; setzn(a))
    ALU(0x40, a ^= m; setzn(a))
    ALU(0x60, adc(m))
    ALU(0xC0, cmp(a, m))
    ALU(0xE0, adc(uint8_t(~m)))
#undef ALU
    case 0xEB: imm(); adc(uint8_t(~rd(addr))); break;  // unofficial SBC alias

    case 0xE0: imm(); cmp(x, rd(addr)); break;
    case 0xE4: zp(); cmp(x, rd(addr)); cyc = 3; break;
    case 0xEC: abs_(); cmp(x, rd(addr)); cyc = 4; break;
    case 0xC0: imm(); cmp(y, rd(addr)); break;
    case 0xC4: zp(); cmp(y, rd(addr)); cyc = 3; break;
    case 0xCC: abs_(); cmp(y, rd(addr)); cyc = 4; break;

    case 0x24: zp(); { uint8_t m = rd(addr); p = (p & ~(Z | V | N)) | ((a & m) ? 0 : Z) | (m & (V | N)); } cyc = 3; break;
    case 0x2C: abs_(); { uint8_t m = rd(addr); p = (p & ~(Z | V | N)) | ((a & m) ? 0 : Z) | (m & (V | N)); } cyc = 4; break;

    // ---- Increments
    case 0xE6: zp(); rmw([&](uint8_t v) { v++; setzn(v); return v; }); cyc = 5; break;
    case 0xF6: zpx(); rmw([&](uint8_t v) { v++; setzn(v); return v; }); cyc = 6; break;
    case 0xEE: abs_(); rmw([&](uint8_t v) { v++; setzn(v); return v; }); cyc = 6; break;
    case 0xFE: absx(); rmw([&](uint8_t v) { v++; setzn(v); return v; }); cyc = 7; break;
    case 0xC6: zp(); rmw([&](uint8_t v) { v--; setzn(v); return v; }); cyc = 5; break;
    case 0xD6: zpx(); rmw([&](uint8_t v) { v--; setzn(v); return v; }); cyc = 6; break;
    case 0xCE: abs_(); rmw([&](uint8_t v) { v--; setzn(v); return v; }); cyc = 6; break;
    case 0xDE: absx(); rmw([&](uint8_t v) { v--; setzn(v); return v; }); cyc = 7; break;
    case 0xE8: x++; setzn(x); break;
    case 0xC8: y++; setzn(y); break;
    case 0xCA: x--; setzn(x); break;
    case 0x88: y--; setzn(y); break;

    // ---- Shifts
#define SHIFT(base, fn)                                              \
  case base + 0x0A: a = fn(a); break;                               \
  case base + 0x06: zp(); rmw(fn); cyc = 5; break;                  \
  case base + 0x16: zpx(); rmw(fn); cyc = 6; break;                 \
  case base + 0x0E: abs_(); rmw(fn); cyc = 6; break;                \
  case base + 0x1E: absx(); rmw(fn); cyc = 7; break;
    SHIFT(0x00, asl)
    SHIFT(0x20, rol_)
    SHIFT(0x40, lsr)
    SHIFT(0x60, ror_)
#undef SHIFT

    // ---- Jumps
    case 0x4C: pc = rd16(pc); cyc = 3; break;
    case 0x6C: pc = rd16_bug(rd16(pc)); cyc = 5; break;
    case 0x20: { uint16_t t = rd16(pc); pc++; push(pc >> 8); push(pc & 0xFF); pc = t; cyc = 6; } break;
    case 0x60: { uint16_t lo = pop(); uint16_t hi = pop(); pc = uint16_t((hi << 8) | lo) + 1; cyc = 6; } break;
    case 0x40: { p = (pop() & ~B) | U; uint16_t lo = pop(); uint16_t hi = pop(); pc = uint16_t((hi << 8) | lo); cyc = 6; } break;
    case 0x00: pc++; interrupt(0xFFFE, true); cyc = 7; break;

    // ---- Branches
    case 0x10: branch(!(p & N)); break;
    case 0x30: branch(p & N); break;
    case 0x50: branch(!(p & V)); break;
    case 0x70: branch(p & V); break;
    case 0x90: branch(!(p & C)); break;
    case 0xB0: branch(p & C); break;
    case 0xD0: branch(!(p & Z)); break;
    case 0xF0: branch(p & Z); break;

    // ---- Flags
    case 0x18: p &= ~C; break;
    case 0x38: p |= C; break;
    case 0x58: p &= ~I; break;
    case 0x78: p |= I; break;
    case 0xB8: p &= ~V; break;
    case 0xD8: p &= ~D; break;
    case 0xF8: p |= D; break;

    // ---- NOPs
    case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
    case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: pc++; break;
    case 0x04: case 0x44: case 0x64: pc++; cyc = 3; break;
    case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: pc++; cyc = 4; break;
    case 0x0C: pc += 2; cyc = 4; break;
    case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: absx(); rd(addr); cyc = 4 + page_cross; break;

    default:
      jammed = true;
      pc--;
      break;
  }
  cycles += cyc;
  return cyc;
}

}  // namespace apo
