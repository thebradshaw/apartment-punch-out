#include "core/nes.h"

#include <cstring>

namespace apo {

bool Nes::load(const std::string& rom_path, std::string& err) {
  if (!load_cartridge(rom_path, cart_, err)) return false;
  mapper_ = std::make_unique<LatchMapper>(cart_);
  ppu_ = std::make_unique<Ppu>(*mapper_);
  cpu_ = std::make_unique<Cpu6502>(*this);
  apu_ = std::make_unique<Apu>([this](uint16_t a) { return mapper_->cpu_read(a); });
  reset();
  return true;
}

void Nes::reset() { cpu_->reset(); }

namespace {
template <typename T>
void copy_into(std::unique_ptr<T>& dst, const T& src) {
  if (dst) *dst = src;
  else dst = std::make_unique<T>(src);
}
}  // namespace

void Nes::save(Snapshot& s) const {
  copy_into(s.cpu, *cpu_);
  copy_into(s.ppu, *ppu_);
  copy_into(s.apu, *apu_);
  copy_into(s.mapper, *mapper_);
  std::memcpy(s.ram, ram_, sizeof ram_);
  std::memcpy(s.pad_state, pad_state_, 2);
  std::memcpy(s.pad_shift, pad_shift_, 2);
  s.strobe = strobe_;
  s.dma_stall = dma_stall_;
}

void Nes::load(const Snapshot& s) {
  // Components hold pointers to each other inside this Nes, so copying them
  // back in place keeps those links valid.
  *cpu_ = *s.cpu;
  *ppu_ = *s.ppu;
  *apu_ = *s.apu;
  *mapper_ = *s.mapper;
  std::memcpy(ram_, s.ram, sizeof ram_);
  std::memcpy(pad_state_, s.pad_state, 2);
  std::memcpy(pad_shift_, s.pad_shift, 2);
  strobe_ = s.strobe;
  dma_stall_ = s.dma_stall;
}

uint8_t Nes::read(uint16_t addr) {
  if (addr < 0x2000) return ram_[addr & 0x7FF];
  if (addr < 0x4000) return ppu_->read_reg(addr);
  if (addr == 0x4016 || addr == 0x4017) {
    int port = addr & 1;
    if (strobe_) return 0x40 | (pad_state_[port] & 1);
    uint8_t bit = pad_shift_[port] & 1;
    pad_shift_[port] = uint8_t(0x80 | (pad_shift_[port] >> 1));
    return 0x40 | bit;
  }
  if (addr == 0x4015) return apu_->read_status();
  if (addr < 0x4020) return 0;
  return mapper_->cpu_read(addr);
}

void Nes::write(uint16_t addr, uint8_t v) {
  if (addr < 0x2000) { ram_[addr & 0x7FF] = v; return; }
  if (addr < 0x4000) { ppu_->write_reg(addr, v); return; }
  if (addr == 0x4014) {
    uint16_t base = uint16_t(v << 8);
    for (int i = 0; i < 256; ++i) ppu_->write_oam(uint8_t(i), read(uint16_t(base + i)));
    dma_stall_ = 513 + int(cpu_->cycles & 1);
    return;
  }
  if (addr == 0x4016) {
    strobe_ = v & 1;
    if (strobe_) { pad_shift_[0] = pad_state_[0]; pad_shift_[1] = pad_state_[1]; }
    return;
  }
  if (addr < 0x4020) { apu_->write(addr, v); return; }
  mapper_->cpu_write(addr, v);
}

void Nes::clock(int cpu_cycles) {
  for (int c = 0; c < cpu_cycles; ++c) {
    apu_->clock();
    for (int i = 0; i < 3; ++i)
      if (ppu_->tick()) cpu_->nmi();
  }
}

void Nes::run_frame() {
  while (!ppu_->frame_ready()) {
    if (cpu_->jammed) { clock(1); continue; }
    int c = cpu_->step();
    if (dma_stall_) { c += dma_stall_; cpu_->cycles += dma_stall_; dma_stall_ = 0; }
    clock(c);
    if (int s = apu_->take_stall()) { cpu_->cycles += s; clock(s); }
  }
}

}  // namespace apo
