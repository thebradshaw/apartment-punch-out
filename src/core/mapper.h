#pragma once
#include <cstdint>

#include "core/archive.h"
#include "core/cart.h"

namespace apo {

// MMC2 (mapper 9, the US carts) and MMC4 (mapper 10, Gold Edition).
// Both swap graphics banks automatically when the picture chip fetches
// tiles $FD or $FE, which is how the large opponent sprites are drawn.
class LatchMapper {
 public:
  explicit LatchMapper(Cartridge& cart);

  uint8_t cpu_read(uint16_t addr) const;
  void cpu_write(uint16_t addr, uint8_t v);

  // PPU pattern-table read ($0000-$1FFF). Updates the latches after the read.
  uint8_t ppu_read(uint16_t addr);
  // Pattern read without latch side effects (debug views).
  uint8_t ppu_peek(uint16_t addr) const;

  // 8 KB bank at $8000 (MMC2).
  int prg_bank() const { return prg_bank_ & 0x0F; }

  bool vertical_mirroring() const { return vertical_; }

  void serialize(Archive& a) {
    a.io(prg_bank_); a.io(chr_); a.io(latch_); a.io(vertical_); a.io(prg_ram_);
  }

 private:
  Cartridge* cart_;
  bool mmc4_;
  uint8_t prg_bank_ = 0;
  uint8_t chr_[4] = {0, 0, 0, 0};  // $B000 $C000 $D000 $E000
  uint8_t latch_[2] = {0xFE, 0xFE};
  bool vertical_ = true;
  uint8_t prg_ram_[0x2000] = {};
};

}  // namespace apo
