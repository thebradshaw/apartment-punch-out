#pragma once
#include <cstdint>

#include "core/archive.h"

namespace apo {

class Bus {
 public:
  virtual ~Bus() = default;
  virtual uint8_t read(uint16_t addr) = 0;
  virtual void write(uint16_t addr, uint8_t v) = 0;
};

// Reference 6502 interpreter (official opcodes). It is the ground truth the
// static recompiler is checked against, and the fallback for any code the
// recompiler cannot prove at build time.
class Cpu6502 {
 public:
  explicit Cpu6502(Bus& bus) : bus_(&bus) {}

  void reset();
  void nmi() { nmi_pending_ = true; }
  bool nmi_waiting() const { return nmi_pending_; }
  // Runs one instruction (or interrupt). Returns CPU cycles used.
  int step();

  uint16_t pc = 0;
  uint8_t a = 0, x = 0, y = 0, sp = 0xFD, p = 0x24;
  uint64_t cycles = 0;
  bool jammed = false;
  uint8_t last_opcode = 0;

  void serialize(Archive& a) {
    a.io(pc); a.io(this->a); a.io(x); a.io(y); a.io(sp); a.io(p);
    a.io(cycles); a.io(jammed); a.io(last_opcode); a.io(nmi_pending_);
  }

 private:
  enum : uint8_t { C = 1, Z = 2, I = 4, D = 8, B = 16, U = 32, V = 64, N = 128 };
  uint8_t rd(uint16_t a_) { return bus_->read(a_); }
  void wr(uint16_t a_, uint8_t v) { bus_->write(a_, v); }
  uint16_t rd16(uint16_t a_) { return uint16_t(rd(a_) | (rd(uint16_t(a_ + 1)) << 8)); }
  uint16_t rd16_bug(uint16_t a_) {
    uint16_t hi = (a_ & 0xFF00) | uint8_t(a_ + 1);
    return uint16_t(rd(a_) | (rd(hi) << 8));
  }
  void push(uint8_t v) { wr(0x100 | sp--, v); }
  uint8_t pop() { return rd(0x100 | ++sp); }
  void setzn(uint8_t v) { p = (p & ~(Z | N)) | (v ? 0 : Z) | (v & N); }
  void interrupt(uint16_t vec, bool brk);

  Bus* bus_;
  bool nmi_pending_ = false;
};

}  // namespace apo
