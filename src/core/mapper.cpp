#include "core/mapper.h"

namespace apo {

LatchMapper::LatchMapper(Cartridge& cart) : cart_(&cart), mmc4_(cart.mapper == 10) {
  vertical_ = cart.vertical_mirroring;
}

uint8_t LatchMapper::cpu_read(uint16_t addr) const {
  if (addr >= 0x6000 && addr < 0x8000) return prg_ram_[addr - 0x6000];
  if (addr < 0x8000) return 0;
  const size_t size = cart_->prg.size();
  size_t off;
  if (!mmc4_) {
    // MMC2: 8 KB switchable at $8000, last three 8 KB banks fixed.
    if (addr < 0xA000) off = size_t(prg_bank_ & 0x0F) * 0x2000 + (addr - 0x8000);
    else off = size - 0x6000 + (addr - 0xA000);
  } else {
    // MMC4: 16 KB switchable at $8000, last 16 KB fixed.
    if (addr < 0xC000) off = size_t(prg_bank_ & 0x0F) * 0x4000 + (addr - 0x8000);
    else off = size - 0x4000 + (addr - 0xC000);
  }
  return cart_->prg[off % size];
}

void LatchMapper::cpu_write(uint16_t addr, uint8_t v) {
  if (addr >= 0x6000 && addr < 0x8000) { prg_ram_[addr - 0x6000] = v; return; }
  switch (addr & 0xF000) {
    case 0xA000: prg_bank_ = v & 0x0F; break;
    case 0xB000: chr_[0] = v & 0x1F; break;
    case 0xC000: chr_[1] = v & 0x1F; break;
    case 0xD000: chr_[2] = v & 0x1F; break;
    case 0xE000: chr_[3] = v & 0x1F; break;
    case 0xF000: vertical_ = !(v & 1); break;
    default: break;
  }
}

uint8_t LatchMapper::ppu_peek(uint16_t addr) const {
  addr &= 0x1FFF;
  int half = addr >> 12;
  uint8_t bank = half == 0 ? (latch_[0] == 0xFD ? chr_[0] : chr_[1])
                           : (latch_[1] == 0xFD ? chr_[2] : chr_[3]);
  size_t off = size_t(bank) * 0x1000 + (addr & 0x0FFF);
  return cart_->chr[off % cart_->chr.size()];
}

uint8_t LatchMapper::ppu_read(uint16_t addr) {
  uint8_t v = ppu_peek(addr);
  addr &= 0x1FFF;
  if (!mmc4_ && (addr == 0x0FD8)) latch_[0] = 0xFD;
  else if (!mmc4_ && (addr == 0x0FE8)) latch_[0] = 0xFE;
  else if (mmc4_ && addr >= 0x0FD8 && addr <= 0x0FDF) latch_[0] = 0xFD;
  else if (mmc4_ && addr >= 0x0FE8 && addr <= 0x0FEF) latch_[0] = 0xFE;
  else if (addr >= 0x1FD8 && addr <= 0x1FDF) latch_[1] = 0xFD;
  else if (addr >= 0x1FE8 && addr <= 0x1FEF) latch_[1] = 0xFE;
  return v;
}

}  // namespace apo
