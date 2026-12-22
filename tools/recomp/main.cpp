// Static recompiler: translates the 6502 code in the player's ROM to C.
// Usage: apo_recomp <rom> <out.c> [--config dir] [--trace trace.txt] [--name file]
//
// Code is found by following every branch, call and jump table from the
// interrupt vectors, plus the entry points in config/<version>.txt ("bank addr"
// in hex; addresses only) for routines reached in ways that cannot be followed
// statically. --trace reads jump targets recorded from real play and prints
// the ones that are still missing, ready to be added there.
//
// Anything that is still missed is run by the interpreter, so a gap costs
// speed, never correctness.
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/cart.h"
#include "core/native.h"

using namespace apo;

namespace {

enum Mode { IMP, ACC, IMM, ZP, ZPX, ZPY, ABS, ABX, ABY, INX, INY, REL, JMP_, IND };
struct Op { const char* name = nullptr; Mode mode = IMP; int cyc = 0; };
Op ops[256];

void def(int code, const char* name, Mode mode, int cyc) { ops[code] = {name, mode, cyc}; }

void build_ops() {
  auto alu = [](int b, const char* n) {
    def(b + 0x09, n, IMM, 2); def(b + 0x05, n, ZP, 3); def(b + 0x15, n, ZPX, 4);
    def(b + 0x0D, n, ABS, 4); def(b + 0x1D, n, ABX, 4); def(b + 0x19, n, ABY, 4);
    def(b + 0x01, n, INX, 6); def(b + 0x11, n, INY, 5);
  };
  alu(0x00, "ORA"); alu(0x20, "AND"); alu(0x40, "EOR"); alu(0x60, "ADC");
  alu(0xC0, "CMP"); alu(0xE0, "SBC"); alu(0xA0, "LDA"); alu(0x80, "STA");
  ops[0x89] = {};
  def(0x9D, "STA", ABX, 5); def(0x99, "STA", ABY, 5); def(0x91, "STA", INY, 6);
  auto shift = [](int b, const char* n) {
    def(b + 0x0A, n, ACC, 2); def(b + 0x06, n, ZP, 5); def(b + 0x16, n, ZPX, 6);
    def(b + 0x0E, n, ABS, 6); def(b + 0x1E, n, ABX, 7);
  };
  shift(0x00, "ASL"); shift(0x20, "ROL"); shift(0x40, "LSR"); shift(0x60, "ROR");
  def(0xE6, "INC", ZP, 5); def(0xF6, "INC", ZPX, 6); def(0xEE, "INC", ABS, 6); def(0xFE, "INC", ABX, 7);
  def(0xC6, "DEC", ZP, 5); def(0xD6, "DEC", ZPX, 6); def(0xCE, "DEC", ABS, 6); def(0xDE, "DEC", ABX, 7);
  def(0xA2, "LDX", IMM, 2); def(0xA6, "LDX", ZP, 3); def(0xB6, "LDX", ZPY, 4); def(0xAE, "LDX", ABS, 4); def(0xBE, "LDX", ABY, 4);
  def(0xA0, "LDY", IMM, 2); def(0xA4, "LDY", ZP, 3); def(0xB4, "LDY", ZPX, 4); def(0xAC, "LDY", ABS, 4); def(0xBC, "LDY", ABX, 4);
  def(0x86, "STX", ZP, 3); def(0x96, "STX", ZPY, 4); def(0x8E, "STX", ABS, 4);
  def(0x84, "STY", ZP, 3); def(0x94, "STY", ZPX, 4); def(0x8C, "STY", ABS, 4);
  def(0xE0, "CPX", IMM, 2); def(0xE4, "CPX", ZP, 3); def(0xEC, "CPX", ABS, 4);
  def(0xC0, "CPY", IMM, 2); def(0xC4, "CPY", ZP, 3); def(0xCC, "CPY", ABS, 4);
  def(0x24, "BIT", ZP, 3); def(0x2C, "BIT", ABS, 4);
  const struct { int c; const char* n; int cy; } imp[] = {
    {0xAA, "TAX", 2}, {0xA8, "TAY", 2}, {0x8A, "TXA", 2}, {0x98, "TYA", 2}, {0xBA, "TSX", 2}, {0x9A, "TXS", 2},
    {0x48, "PHA", 3}, {0x08, "PHP", 3}, {0x68, "PLA", 4}, {0x28, "PLP", 4},
    {0xE8, "INX", 2}, {0xC8, "INY", 2}, {0xCA, "DEX", 2}, {0x88, "DEY", 2},
    {0x18, "CLC", 2}, {0x38, "SEC", 2}, {0x58, "CLI", 2}, {0x78, "SEI", 2}, {0xB8, "CLV", 2}, {0xD8, "CLD", 2}, {0xF8, "SED", 2},
    {0xEA, "NOP", 2}, {0x60, "RTS", 6}, {0x40, "RTI", 6}};
  for (auto& i : imp) def(i.c, i.n, IMP, i.cy);
  def(0x4C, "JMP", JMP_, 3); def(0x6C, "JMP", IND, 5); def(0x20, "JSR", JMP_, 6);
  const struct { int c; const char* n; } br[] = {{0x10, "BPL"}, {0x30, "BMI"}, {0x50, "BVC"}, {0x70, "BVS"},
                                                 {0x90, "BCC"}, {0xB0, "BCS"}, {0xD0, "BNE"}, {0xF0, "BEQ"}};
  for (auto& b : br) def(b.c, b.n, REL, 2);
}

int length(Mode m) {
  switch (m) {
    case IMP: case ACC: return 1;
    case ABS: case ABX: case ABY: case JMP_: case IND: return 3;
    default: return 2;
  }
}

// A place in the program: 8 KB bank and CPU address.
using Loc = std::pair<int, int>;

struct Insn {
  Op op;
  int addr, code, arg, len;
  int next() const { return addr + len; }
  bool is(const char* n) const { return !std::strcmp(op.name, n); }
  bool writes() const { return is("STA") || is("STX") || is("STY"); }
  bool rmw() const {
    return op.mode != ACC && (is("INC") || is("DEC") || is("ASL") || is("LSR") || is("ROL") || is("ROR"));
  }
  int target() const { return op.mode == REL ? uint16_t(addr + 2 + int8_t(arg)) : arg; }
  bool ends() const { return is("JMP") || is("RTS") || is("RTI") || is("JSR"); }
};

class Recompiler {
 public:
  explicit Recompiler(const Cartridge& cart) : cart_(cart), banks_(int(cart.prg.size() / 0x2000)) {}

  int byte(Loc l) const { return cart_.prg[size_t(l.first) * 0x2000 + (l.second & 0x1FFF)]; }
  // Which bank an address is in, seen from code in `from`.
  // -1: the switchable window seen from fixed code (unknown), or not ROM.
  int bank_of(int addr, int from) const {
    if (addr < 0x8000 || addr > 0xFFFF) return -1;
    if (addr >= 0xA000) return banks_ - 3 + ((addr - 0xA000) >> 13);
    return from < banks_ - 3 ? from : -1;
  }

  void entry(Loc l) {
    if (l.first < 0 || l.first >= banks_) return;
    entries_.insert(l);
    push(l);
  }

  void vectors() {
    for (int v : {0xFFFA, 0xFFFC, 0xFFFE}) {
      const int t = byte({banks_ - 1, v}) | (byte({banks_ - 1, v + 1}) << 8);
      entry({bank_of(t, banks_ - 1), t});
    }
  }

  // Fixed code calling into the switchable window: which bank is in place is
  // only known at run time. Each bank starts with a row of JMPs to its public
  // routines, so take every bank that has a JMP at that address.
  void any_bank(int addr) {
    if (addr < 0x8000 || addr >= 0xA000) return;
    for (int b = 0; b < banks_ - 3; ++b) {
      Insn i;
      if (!decode({b, addr}, i) || i.code != 0x4C || i.arg < 0x8000) continue;
      Insn t;
      if (decode({bank_of(i.arg, b), i.arg}, t)) entry({b, addr});
    }
  }

  void follow() {
    while (!work_.empty()) {
      Loc l = work_.front();
      work_.pop_front();
      walk(l);
    }
  }

  bool known(Loc l) const { return code_.count(l) != 0; }
  void emit(FILE* f);
  size_t instructions() const { return code_.size(); }

 private:
  void push(Loc l) { if (!code_.count(l)) work_.push_back(l); leaders_.insert(l); }

  bool decode(Loc l, Insn& i) const {
    const int c = byte(l);
    if (!ops[c].name) return false;
    i.op = ops[c]; i.code = c; i.addr = l.second; i.len = length(i.op.mode);
    if (((l.second & 0x1FFF) + i.len) > 0x2000) return false;  // straddles two banks
    i.arg = i.len > 1 ? byte({l.first, l.second + 1}) : 0;
    if (i.len > 2) i.arg |= byte({l.first, l.second + 2}) << 8;
    return true;
  }

  // The game's jump-table call: pulls its own return address and jumps
  // through the table that follows the JSR.
  bool is_table_call(const Loc start) {
    Loc l = start;
    auto it = table_call_.find(start);
    if (it != table_call_.end()) return it->second;
    bool pulls = false, jumps = false;
    Insn i;
    for (int n = 0; n < 24 && decode(l, i); ++n) {
      if (i.is("PLA")) pulls = true;
      if (i.op.mode == IND) { jumps = true; break; }
      if (i.ends() || i.op.mode == REL) break;
      l.second = i.next();
    }
    return table_call_[start] = pulls && jumps;
  }

  void table(int bank, int addr) {
    // The table runs until the first routine it points at (or implausible data).
    int end = 0x10000;
    for (int a = addr; a + 1 < end && a - addr < 256; a += 2) {
      if (((a & 0x1FFF) + 2) > 0x2000) break;
      const int t = byte({bank, a}) | (byte({bank, a + 1}) << 8);
      const int b = bank_of(t, bank);
      if (t < 0x8000) break;
      if (t > addr && t < end && t - addr < 512) end = t;
      if (b < 0) continue;
      Insn i;
      if (!decode({b, t}, i)) break;
      entry({b, t});
    }
  }

  void walk(Loc l) {
    while (!code_.count(l)) {
      Insn i;
      if (!decode(l, i)) return;
      code_[l] = i;
      const Loc next{l.first, i.next()};
      if (i.op.mode == REL) {
        const Loc t{bank_of(i.target(), l.first), i.target()};
        if (t.first == l.first) push(t);
        else entry(t);
        leaders_.insert(next);
      } else if (i.is("JSR")) {
        const Loc t{bank_of(i.arg, l.first), i.arg};
        if (t.first < 0) any_bank(t.second);
        entry(t);
        if (t.first >= 0 && is_table_call(t)) { table(l.first, next.second); return; }
        leaders_.insert(next);
      } else if (i.is("JMP")) {
        if (i.op.mode == JMP_) {
          const Loc t{bank_of(i.arg, l.first), i.arg};
          if (t.first < 0) any_bank(t.second);
          if (t.first == l.first) push(t);
          else entry(t);
        }
        return;
      } else if (i.is("RTS") || i.is("RTI")) {
        return;
      } else if ((i.writes() || i.rmw()) && i.op.mode == ABS && i.arg >= 0x2000) {
        leaders_.insert(next);
      }
      if (!in_bank(next)) return;
      l = next;
    }
  }
  static bool in_bank(Loc l) { return (l.second & 0x1FFF) != 0; }

  void emit_insn(FILE* f, const Insn& i, Loc l, int fn_lo, int fn_hi);
  void go(FILE* f, Loc from, int target, int fn_lo, int fn_hi);

  const Cartridge& cart_;
  int banks_;
  std::map<Loc, Insn> code_;
  std::set<Loc> entries_, leaders_;
  std::map<Loc, bool> table_call_;
  std::deque<Loc> work_;
};

std::string disassemble(const Insn& i) {
  char b[40];
  const char* n = i.op.name;
  switch (i.op.mode) {
    case IMP: std::snprintf(b, sizeof b, "%s", n); break;
    case ACC: std::snprintf(b, sizeof b, "%s A", n); break;
    case IMM: std::snprintf(b, sizeof b, "%s #$%02X", n, i.arg); break;
    case ZP: std::snprintf(b, sizeof b, "%s $%02X", n, i.arg); break;
    case ZPX: std::snprintf(b, sizeof b, "%s $%02X,X", n, i.arg); break;
    case ZPY: std::snprintf(b, sizeof b, "%s $%02X,Y", n, i.arg); break;
    case ABX: std::snprintf(b, sizeof b, "%s $%04X,X", n, i.arg); break;
    case ABY: std::snprintf(b, sizeof b, "%s $%04X,Y", n, i.arg); break;
    case INX: std::snprintf(b, sizeof b, "%s ($%02X,X)", n, i.arg); break;
    case INY: std::snprintf(b, sizeof b, "%s ($%02X),Y", n, i.arg); break;
    case IND: std::snprintf(b, sizeof b, "%s ($%04X)", n, i.arg); break;
    default: std::snprintf(b, sizeof b, "%s $%04X", n, i.target()); break;
  }
  return b;
}

// Jump inside the bank: a goto when the target is in this routine.
void Recompiler::go(FILE* f, Loc from, int target, int fn_lo, int fn_hi) {
  const Loc t{bank_of(target, from.first), target};
  if (t.first == from.first && target >= fn_lo && target < fn_hi && leaders_.count(t) && code_.count(t))
    std::fprintf(f, "goto L%04X;", target);
  else
    std::fprintf(f, "EXIT(0x%04X);", target);
}

void Recompiler::emit_insn(FILE* f, const Insn& i, Loc l, int fn_lo, int fn_hi) {
  std::fprintf(f, "  /* %04X  %-14s */ ", i.addr, disassemble(i).c_str());
  const int cyc = i.op.cyc;
  auto done = [&] { std::fprintf(f, " cy += %d;\n", cyc); };

  if (i.op.mode == REL) {
    const char* cond = i.is("BPL") ? "!(n & 0x80)" : i.is("BMI") ? "(n & 0x80)" : i.is("BVC") ? "!V" : i.is("BVS") ? "V"
                     : i.is("BCC") ? "!C" : i.is("BCS") ? "C" : i.is("BNE") ? "z" : "!z";
    const int taken = ((i.target() ^ i.next()) & 0xFF00) ? 4 : 3;
    std::fprintf(f, "if (%s) { cy += %d; ", cond, taken);
    go(f, l, i.target(), fn_lo, fn_hi);
    std::fprintf(f, " } cy += 2;\n");
    return;
  }
  if (i.is("JSR")) {
    std::fprintf(f, "PUSH(0x%02X); PUSH(0x%02X); cy += 6; EXIT(0x%04X);\n", (i.next() - 1) >> 8, (i.next() - 1) & 0xFF, i.arg);
    return;
  }
  if (i.is("JMP")) {
    if (i.op.mode == JMP_) { std::fprintf(f, "cy += 3; "); go(f, l, i.arg, fn_lo, fn_hi); std::fprintf(f, "\n"); }
    else {
      // The 6502 does not carry into the high byte of the pointer.
      const int hi = (i.arg & 0xFF00) | ((i.arg + 1) & 0xFF);
      std::fprintf(f, "ad = RD(0x%04X); ad |= (uint16_t)(RD(0x%04X) << 8); cy += 5; EXIT(ad);\n", i.arg, hi);
    }
    return;
  }
  if (i.is("RTS")) { std::fprintf(f, "ad = POP(); ad |= (uint16_t)(POP() << 8); cy += 6; EXIT(ad + 1);\n"); return; }
  if (i.is("RTI")) { std::fprintf(f, "UNPACK_P(POP()); ad = POP(); ad |= (uint16_t)(POP() << 8); cy += 6; EXIT(ad);\n"); return; }

  if (i.op.mode == IMP) {
    static const std::map<std::string, const char*> k = {
      {"TAX", "X = A; NZ(X);"}, {"TAY", "Y = A; NZ(Y);"}, {"TXA", "A = X; NZ(A);"}, {"TYA", "A = Y; NZ(A);"},
      {"TSX", "X = S; NZ(X);"}, {"TXS", "S = X;"}, {"PHA", "PUSH(A);"}, {"PHP", "PUSH(PACK_P() | 0x10);"},
      {"PLA", "A = POP(); NZ(A);"}, {"PLP", "UNPACK_P(POP());"}, {"INX", "X++; NZ(X);"}, {"INY", "Y++; NZ(Y);"},
      {"DEX", "X--; NZ(X);"}, {"DEY", "Y--; NZ(Y);"}, {"CLC", "C = 0;"}, {"SEC", "C = 1;"}, {"CLI", "ID &= 8;"},
      {"SEI", "ID |= 4;"}, {"CLV", "V = 0;"}, {"CLD", "ID &= 4;"}, {"SED", "ID |= 8;"}, {"NOP", ""}};
    std::fprintf(f, "%s", k.at(i.op.name));
    done();
    return;
  }
  if (i.op.mode == ACC) { std::fprintf(f, "A = %s(A);", i.op.name); done(); return; }

  // Memory operands. `where` says what the address can be.
  enum { RAM, ROM_, IO, ANY } where = ANY;
  char ea[64];
  bool crosses = false;
  switch (i.op.mode) {
    case ZP: std::snprintf(ea, sizeof ea, "0x%02X", i.arg); where = RAM; break;
    case ZPX: std::snprintf(ea, sizeof ea, "(uint8_t)(0x%02X + X)", i.arg); where = RAM; break;
    case ZPY: std::snprintf(ea, sizeof ea, "(uint8_t)(0x%02X + Y)", i.arg); where = RAM; break;
    case ABS:
      where = i.arg < 0x2000 ? RAM : i.arg >= 0x8000 ? ROM_ : IO;
      std::snprintf(ea, sizeof ea, "0x%04X", where == RAM ? i.arg & 0x7FF : i.arg);
      break;
    case ABX: case ABY: {
      const char r = i.op.mode == ABX ? 'X' : 'Y';
      if (i.arg + 255 < 0x800) { where = RAM; std::snprintf(ea, sizeof ea, "0x%04X + %c", i.arg, r); }
      else if (i.arg >= 0x8000 && i.arg + 255 <= 0xFFFF) { where = ROM_; std::snprintf(ea, sizeof ea, "ad"); }
      else std::snprintf(ea, sizeof ea, "ad");
      if (where != RAM) std::fprintf(f, "ad = (uint16_t)(0x%04X + %c); ", i.arg, r);
      crosses = true;
      break;
    }
    case INX: std::fprintf(f, "ad = ZW(0x%02X + X); ", i.arg); std::snprintf(ea, sizeof ea, "ad"); break;
    case INY:
      std::fprintf(f, "ad = (uint16_t)(ZW(0x%02X) + Y); ", i.arg);
      std::snprintf(ea, sizeof ea, "ad");
      crosses = true;
      break;
    default: break;
  }

  if (i.writes()) {
    const char r = i.op.name[2];
    if (where == RAM) { std::fprintf(f, "ram[%s] = %c;", ea, r); done(); }
    else if (where == ANY) {
      std::fprintf(f, "if (ad < 0x2000) ram[ad & 0x7FF] = %c; else { IOW(ad, %c); cy += %d; EXIT(0x%04X); }", r, r, cyc, i.next());
      done();
    } else std::fprintf(f, "IOW(%s, %c); cy += %d; EXIT(0x%04X);\n", ea, r, cyc, i.next());
    return;
  }
  if (i.rmw()) {
    if (where == RAM) {
      std::fprintf(f, "{ uint8_t* r = &ram[%s]; m = *r; *r = %s(m); }", ea, i.op.name);
      done();
    } else {
      if (where == ANY) std::fprintf(f, "if (ad < 0x2000) { m = ram[ad & 0x7FF]; ram[ad & 0x7FF] = %s(m); } else ", i.op.name);
      std::fprintf(f, "{ m = RD(%s); IOW(%s, m); IOW(%s, %s(m)); cy += %d; EXIT(0x%04X); }", ea, ea, ea, i.op.name, cyc, i.next());
      done();
    }
    return;
  }

  // Reading across a page takes one more cycle. Worked out before the load,
  // which may replace the index register, and added after it.
  if (i.op.mode == INY) std::fprintf(f, "px = CROSS(ad - Y, ad); ");
  else if (crosses && (i.arg & 0xFF)) std::fprintf(f, "px = CROSS(0x%04X, 0x%04X + %c); ", i.arg, i.arg, i.op.mode == ABX ? 'X' : 'Y');
  else crosses = false;

  char v[80];
  if (i.op.mode == IMM) std::snprintf(v, sizeof v, "0x%02X", i.arg);
  else std::snprintf(v, sizeof v, where == RAM ? "ram[%s]" : where == ROM_ ? "ROM(%s)" : where == IO ? "IOR(%s)" : "RD(%s)", ea);
  const std::string n = i.op.name;
  if (n == "LDA") std::fprintf(f, "A = %s; NZ(A);", v);
  else if (n == "LDX") std::fprintf(f, "X = %s; NZ(X);", v);
  else if (n == "LDY") std::fprintf(f, "Y = %s; NZ(Y);", v);
  else if (n == "ORA") std::fprintf(f, "A |= %s; NZ(A);", v);
  else if (n == "AND") std::fprintf(f, "A &= %s; NZ(A);", v);
  else if (n == "EOR") std::fprintf(f, "A ^= %s; NZ(A);", v);
  else if (n == "ADC") std::fprintf(f, "ADC(%s);", v);
  else if (n == "SBC") std::fprintf(f, "ADC((uint8_t)~%s);", v);
  else if (n == "CMP") std::fprintf(f, "CMP(A, %s);", v);
  else if (n == "CPX") std::fprintf(f, "CMP(X, %s);", v);
  else if (n == "CPY") std::fprintf(f, "CMP(Y, %s);", v);
  else if (n == "BIT") std::fprintf(f, "BIT(%s);", v);
  if (crosses) std::fprintf(f, " cy += px;");
  done();
}

void Recompiler::emit(FILE* f) {
  std::fprintf(f, "/* Generated by apo_recomp from your own ROM. Contains game code: never\n"
                  " * commit or share this file. */\n#include \"core/native_rt.h\"\n\n");
  // Routines: every entry point owns the code up to the next one.
  struct Fn { Loc start; int hi; std::vector<Loc> heads; };
  std::vector<Fn> fns;
  int prev_end = -1, prev_bank = -1;
  for (auto& [l, i] : code_) {
    // Unreferenced fall-through after a gap also needs a head.
    if (l.first != prev_bank || l.second != prev_end) leaders_.insert(l);
    prev_bank = l.first; prev_end = i.next();
    if (fns.empty() || fns.back().start.first != l.first || entries_.count(l)) {
      if (!fns.empty()) fns.back().hi = fns.back().start.first == l.first ? l.second : 0x10000;
      fns.push_back({l, 0x10000, {}});
      leaders_.insert(l);
    }
    if (leaders_.count(l)) fns.back().heads.push_back(l);
  }
  for (auto& fn : fns) {
    std::fprintf(f, "static void bank%02d_%04X(ApoCtx* c) {\n  ENTER\n  switch (c->pc) {\n", fn.start.first, fn.start.second);
    for (auto& h : fn.heads) std::fprintf(f, "    case 0x%04X: goto L%04X;\n", h.second, h.second);
    std::fprintf(f, "    default: return;\n  }\n");
    for (size_t h = 0; h < fn.heads.size(); ++h) {
      Loc l = fn.heads[h];
      std::vector<const Insn*> body;
      int max = 0;
      bool ended = false;
      while (true) {
        auto it = code_.find(l);
        if (it == code_.end()) break;
        if (!body.empty() && (leaders_.count(l) || l.second >= fn.hi)) break;
        const Insn& i = it->second;
        body.push_back(&i);
        max += i.op.cyc + (i.op.mode == REL ? 2 : (i.op.mode == ABX || i.op.mode == ABY || i.op.mode == INY) ? 1 : 0);
        if (i.ends()) { ended = true; break; }
        l.second = i.next();
        if (!in_bank(l)) break;
      }
      std::fprintf(f, "L%04X: BLOCK(0x%04X, %d);\n", fn.heads[h].second, fn.heads[h].second, max);
      for (const Insn* i : body) emit_insn(f, *i, {fn.start.first, i->addr}, fn.start.second, fn.hi);
      if (!ended) {
        const bool falls = h + 1 < fn.heads.size() && fn.heads[h + 1].second == l.second;
        if (!falls) { std::fprintf(f, "  "); go(f, fn.heads[h], l.second, fn.start.second, fn.hi); std::fprintf(f, "\n"); }
      }
    }
    std::fprintf(f, "}\n\n");
  }
  size_t count = 0;
  std::fprintf(f, "static const ApoEntry kEntries[] = {\n");
  for (auto& fn : fns)
    for (auto& h : fn.heads) {
      std::fprintf(f, "  {%d, 0x%04X, bank%02d_%04X},\n", h.first, h.second, fn.start.first, fn.start.second);
      ++count;
    }
  std::fprintf(f, "};\n\nstatic const ApoNativeModule kModule = {APO_NATIVE_ABI, \"%s\", %zu, kEntries};\n\n"
                  "#ifdef _WIN32\n__declspec(dllexport)\n#else\n__attribute__((visibility(\"default\")))\n#endif\n"
                  "const ApoNativeModule* apo_native_module(void);\n"
                  "const ApoNativeModule* apo_native_module(void) { return &kModule; }\n", cart_.sha1.c_str(), count);
  std::printf("%zu routines, %zu blocks, %zu instructions\n", fns.size(), count, code_.size());
}

std::vector<Loc> read_locs(const std::string& path) {
  std::vector<Loc> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    unsigned b, a;
    if (line.empty() || line[0] == '#') continue;
    if (std::sscanf(line.c_str(), "%x %x", &b, &a) == 2) out.push_back({int(b), int(a)});
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  std::string trace, config, name_file;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
    else if (!std::strcmp(argv[i], "--config") && i + 1 < argc) config = argv[++i];
    else if (!std::strcmp(argv[i], "--name") && i + 1 < argc) name_file = argv[++i];
    else args.push_back(argv[i]);
  }
  if (args.size() < 2) {
    std::fprintf(stderr, "usage: apo_recomp <rom> <out.c> [--config dir] [--trace trace.txt] [--name file]\n");
    return 2;
  }
  Cartridge cart;
  std::string err;
  if (!load_cartridge(args[0], cart, err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
  if (cart.mapper != 9) { std::fprintf(stderr, "error: only mapper 9 (MMC2) is supported\n"); return 1; }
  build_ops();
  Recompiler r(cart);
  r.vectors();
  r.follow();
  const std::string module = native_module_name(cart.version);
  if (!config.empty()) {
    const std::string stem = module.substr(7, module.rfind('.') - 7);  // "mike-tyson"
    for (Loc l : read_locs(config + "/" + stem + ".txt")) { r.entry(l); r.follow(); }
  }
  if (!trace.empty()) {
    for (Loc l : read_locs(trace)) {
      if (r.known(l)) continue;
      std::printf("missing %02x %04x\n", l.first, l.second);
      r.entry(l);
      r.follow();
    }
  }
  FILE* f = std::fopen(args[1].c_str(), "wb");
  if (!f) { std::fprintf(stderr, "error: cannot write %s\n", args[1].c_str()); return 1; }
  r.emit(f);
  std::fclose(f);
  if (!name_file.empty()) std::ofstream(name_file, std::ios::binary) << module;
  return 0;
}
