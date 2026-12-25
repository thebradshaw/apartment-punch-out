#include "core/ppu.h"

namespace apo {

namespace {
inline bool rendering(uint8_t mask) { return mask & 0x18; }
}

uint16_t Ppu::nt_index(uint16_t addr) const {
  addr = (addr - 0x2000) & 0x0FFF;
  if (mapper_->vertical_mirroring()) return addr & 0x07FF;
  return uint16_t(((addr >> 1) & 0x0400) | (addr & 0x03FF));
}

uint8_t Ppu::vram_read(uint16_t addr) {
  addr &= 0x3FFF;
  if (addr < 0x2000) return mapper_->ppu_read(addr);
  if (addr < 0x3F00) return nt_[nt_index(addr)];
  uint8_t i = addr & 0x1F;
  if ((i & 0x13) == 0x10) i &= ~0x10;
  return pal_[i];
}

void Ppu::vram_write(uint16_t addr, uint8_t v) {
  addr &= 0x3FFF;
  if (addr < 0x2000) return;  // CHR ROM
  if (addr < 0x3F00) { nt_[nt_index(addr)] = v; return; }
  uint8_t i = addr & 0x1F;
  if ((i & 0x13) == 0x10) i &= ~0x10;
  pal_[i] = v & 0x3F;
}

uint8_t Ppu::read_reg(uint16_t addr) {
  switch (addr & 7) {
    case 2: {
      uint8_t r = (status_ & 0xE0) | (open_bus_ & 0x1F);
      status_ &= ~0x80;
      w_ = false;
      open_bus_ = r;
      return r;
    }
    case 4: return open_bus_ = oam_[oam_addr_];
    case 7: {
      uint8_t r;
      if ((v_ & 0x3FFF) >= 0x3F00) {
        r = vram_read(v_);
        read_buf_ = nt_[nt_index(v_ & 0x2FFF)];
      } else {
        r = read_buf_;
        read_buf_ = vram_read(v_);
      }
      v_ += (ctrl_ & 4) ? 32 : 1;
      return open_bus_ = r;
    }
    default: return open_bus_;
  }
}

void Ppu::write_reg(uint16_t addr, uint8_t v) {
  open_bus_ = v;
  switch (addr & 7) {
    case 0: {
      bool was = ctrl_ & 0x80;
      ctrl_ = v;
      t_ = (t_ & 0xF3FF) | uint16_t((v & 3) << 10);
      if (!was && (v & 0x80) && (status_ & 0x80)) nmi_line_ = true;
      break;
    }
    case 1: mask_ = v; break;
    case 3: oam_addr_ = v; break;
    case 4: oam_[oam_addr_++] = v; break;
    case 5:
      if (!w_) { t_ = (t_ & 0xFFE0) | (v >> 3); fine_x_ = v & 7; }
      else t_ = (t_ & 0x8C1F) | uint16_t((v & 7) << 12) | uint16_t((v & 0xF8) << 2);
      w_ = !w_;
      break;
    case 6:
      if (!w_) t_ = (t_ & 0x00FF) | uint16_t((v & 0x3F) << 8);
      else { t_ = (t_ & 0xFF00) | v; v_ = t_; }
      w_ = !w_;
      break;
    case 7:
      if ((v_ & 0x3FFF) >= 0x2000 && (v_ & 0x3FFF) < 0x3F00) nt_writes_++;
      vram_write(v_, v);
      v_ += (ctrl_ & 4) ? 32 : 1;
      break;
  }
}

void Ppu::inc_x() {
  if ((v_ & 0x1F) == 31) { v_ &= ~0x1F; v_ ^= 0x0400; }
  else v_++;
}

void Ppu::inc_y() {
  if ((v_ & 0x7000) != 0x7000) { v_ += 0x1000; return; }
  v_ &= ~0x7000;
  int y = (v_ & 0x03E0) >> 5;
  if (y == 29) { y = 0; v_ ^= 0x0800; }
  else if (y == 31) y = 0;
  else y++;
  v_ = (v_ & ~0x03E0) | uint16_t(y << 5);
}

void Ppu::render_sides(int line, uint16_t v0, uint8_t fine_x) {
  const bool show_bg = mask_ & 0x08;
  const uint8_t gray = (mask_ & 1) ? 0x30 : 0x3F;
  const int x0 = ((((v0 >> 10) & 1) << 8) | ((v0 & 31) << 3)) + fine_x;
  const uint16_t vrow = v0 & 0x7BE0;  // fine Y, vertical nametable, coarse Y
  for (int side = 0; side < 2; ++side) {
    uint8_t* out = side == 0 ? side_l_[line] : side_r_[line];
    const int start = side == 0 ? -kSide : 256;
    const int count = side == 0 ? kSide + 8 : kSide;
    int cached = -1;
    uint8_t lo = 0, hi = 0, palsel = 0;
    for (int i = 0; i < count; ++i) {
      if (!show_bg) { out[i] = pal_[0] & gray; continue; }
      const int X = (x0 + start + i) & 511;
      const int col = X >> 3;
      if (col != cached) {
        cached = col;
        const uint16_t v = uint16_t(vrow | ((col >> 5) << 10) | (col & 31));
        const uint8_t id = nt_[nt_index(0x2000 | (v & 0x0FFF))];
        const uint8_t at = nt_[nt_index(0x23C0 | (v & 0x0C00) | ((v >> 4) & 0x38) | ((v >> 2) & 0x07))];
        palsel = (at >> (((v >> 4) & 4) | (v & 2))) & 3;
        const uint16_t base = uint16_t(((ctrl_ & 0x10) << 8) | (id << 4) | ((v >> 12) & 7));
        lo = mapper_->ppu_peek(base);
        hi = mapper_->ppu_peek(base + 8);
      }
      const int b = 7 - (X & 7);
      const uint8_t px = uint8_t(((lo >> b) & 1) | (((hi >> b) & 1) << 1));
      out[i] = pal_[px ? ((palsel << 2) | px) : 0] & gray;
    }
  }
}

void Ppu::sprite_row(uint8_t tile, uint8_t attr, int row, uint8_t& lo, uint8_t& hi) const {
  const int h = (ctrl_ & 0x20) ? 16 : 8;
  if (attr & 0x80) row = h - 1 - row;
  uint16_t base;
  if (h == 16) {
    base = uint16_t(((tile & 1) << 12) | ((tile & 0xFE) << 4));
    if (row >= 8) { base += 16; row -= 8; }
  } else {
    base = uint16_t(((ctrl_ & 0x08) << 9) | (tile << 4));
  }
  lo = mapper_->ppu_peek(uint16_t(base + row));
  hi = mapper_->ppu_peek(uint16_t(base + row + 8));
  if (attr & 0x40) {  // mirror horizontally
    auto rev = [](uint8_t b) {
      b = uint8_t((b & 0xF0) >> 4 | (b & 0x0F) << 4);
      b = uint8_t((b & 0xCC) >> 2 | (b & 0x33) << 2);
      return uint8_t((b & 0xAA) >> 1 | (b & 0x55) << 1);
    };
    lo = rev(lo);
    hi = rev(hi);
  }
}

void Ppu::render_line(int line) {
  uint8_t bg[256 + 16];
  line_fx_[line] = fine_x_;
  line_fy_[line] = uint8_t((v_ >> 12) & 7);
  line_sx_[line] = uint16_t((((v_ >> 10) & 1) << 8) | ((v_ & 31) << 3) | fine_x_);
  line_sy_[line] = uint8_t(((v_ >> 5) & 31) * 8 + ((v_ >> 12) & 7));
  render_sides(line, v_, fine_x_);
  // Background: 33 tiles fetched left to right, as hardware does.
  const bool show_bg = mask_ & 0x08;
  for (int tile = 0; tile < 33; ++tile) {
    uint8_t id = vram_read(0x2000 | (v_ & 0x0FFF));
    uint8_t at = vram_read(0x23C0 | (v_ & 0x0C00) | ((v_ >> 4) & 0x38) | ((v_ >> 2) & 0x07));
    uint8_t palsel = (at >> (((v_ >> 4) & 4) | (v_ & 2))) & 3;
    uint16_t base = uint16_t(((ctrl_ & 0x10) << 8) | (id << 4) | ((v_ >> 12) & 7));
    uint8_t lo = vram_read(base);
    uint8_t hi = vram_read(base + 8);
    for (int b = 0; b < 8; ++b) {
      uint8_t px = uint8_t(((lo >> (7 - b)) & 1) | (((hi >> (7 - b)) & 1) << 1));
      bg[tile * 8 + b] = px ? uint8_t((palsel << 2) | px) : 0;
    }
    inc_x();
  }
  // Hardware fetches a 34th tile at the end of the line. Its pattern read can
  // flip the MMC2/MMC4 latch, so it must happen even though it is not drawn.
  {
    uint8_t id = vram_read(0x2000 | (v_ & 0x0FFF));
    uint16_t base = uint16_t(((ctrl_ & 0x10) << 8) | (id << 4) | ((v_ >> 12) & 7));
    vram_read(base);
    vram_read(base + 8);
  }

  uint8_t* out = frame_ + line * kWidth;
  uint8_t* bg_out = bg_frame_ + line * kWidth;
  left_clip_[line] = !(mask_ & 0x02);
  const bool show_spr = mask_ & 0x10;
  for (int x = 0; x < 256; ++x) {
    uint8_t b = show_bg && (x >= 8 || (mask_ & 0x02)) ? bg[x + fine_x_] : 0;
    bg_out[x] = pal_[(b & 3) ? b : 0] & ((mask_ & 1) ? 0x30 : 0x3F);
    bg_index_[line * kWidth + x] = (b & 3) ? b : 0;
    uint8_t color = b;
    uint8_t owner = 0, layer = 0xFF;
    if (show_spr && (x >= 8 || (mask_ & 0x04))) {
      for (int i = 0; i < line_spr_count_; ++i) {
        const LineSprite& s = line_spr_[i];
        int dx = x - s.x;
        if (dx < 0 || dx > 7) continue;
        int bit = (s.attr & 0x40) ? dx : 7 - dx;
        uint8_t px = uint8_t(((s.lo >> bit) & 1) | (((s.hi >> bit) & 1) << 1));
        if (!px) continue;
        if (s.zero && (b & 3) && x != 255) status_ |= 0x40;
        if (!s.zero) layer = sprite_color(s.attr, px);
        if (!(b & 3) || !(s.attr & 0x20)) {
          color = uint8_t(0x10 | ((s.attr & 3) << 2) | px);
          owner = s.owner;
        }
        break;
      }
    }
    out[x] = pal_[(color & 3) ? color : 0] & ((mask_ & 1) ? 0x30 : 0x3F);
    spr_owner_[line * kWidth + x] = owner;
    spr_layer_[line * kWidth + x] = layer;
  }

  uint8_t* over = spr_over_[line];
  for (int k = 0; k < 8; ++k) over[k] = 0xFF;
  for (int i = line_spr_count_ - 1; show_spr && i >= 0; --i) {
    const LineSprite& s = line_spr_[i];
    if (s.zero || (s.attr & 0x20)) continue;
    for (int x = 256; x <= s.x + 7; ++x) {
      const int dx = x - s.x, bit = (s.attr & 0x40) ? dx : 7 - dx;
      const int px = ((s.lo >> bit) & 1) | (((s.hi >> bit) & 1) << 1);
      if (px) over[x - 256] = sprite_color(s.attr, px);
    }
  }
}

void Ppu::eval_sprites(int line) {
  // Picks the sprites that cover `line` (they appear one line lower on screen)
  // and fetches their patterns, as dots 257-320 do.
  const int h = (ctrl_ & 0x20) ? 16 : 8;
  line_spr_count_ = 0;
  int found = 0;
  for (int i = 0; i < 64; ++i) {
    int y = oam_[i * 4];
    int row = line - y;
    if (row < 0 || row >= h) continue;
    if (found == 8) { status_ |= 0x20; break; }
    uint8_t tile = oam_[i * 4 + 1], attr = oam_[i * 4 + 2];
    if (attr & 0x80) row = h - 1 - row;
    uint16_t base;
    if (h == 16) base = uint16_t(((tile & 1) << 12) | ((tile & 0xFE) << 4) | (row >= 8 ? 16 : 0) | (row & 7));
    else base = uint16_t(((ctrl_ & 0x08) << 9) | (tile << 4) | row);
    LineSprite& s = line_spr_[found++];
    s.x = oam_[i * 4 + 3];
    s.attr = attr;
    s.lo = vram_read(base);
    s.hi = vram_read(base + 8);
    s.zero = (i == 0);
    s.owner = uint8_t(i + 1);
  }
  // Hardware still fetches $FF tiles for empty slots; this can toggle latches.
  for (int i = found; i < 8; ++i) {
    uint16_t base = (h == 16) ? 0x1FF0 : uint16_t(((ctrl_ & 0x08) << 9) | 0xFF0);
    vram_read(base);
    vram_read(base + 8);
  }
  line_spr_count_ = found;
}

bool Ppu::tick() {
  bool nmi = false;
  const bool render = rendering(mask_);

  if (line_ < 240 || line_ == 261) {
    if (line_ == 261 && dot_ == 1) {
      status_ &= ~0xE0;
      for (int i = 0; i < 256; ++i) frame_oam_[i] = oam_[i];
    }
    if (render) {
      if (line_ < 240 && dot_ == 256) {
        render_line(line_);
        // render_line stepped x 33 times; hardware also increments y here.
        inc_y();
      } else if (line_ == 261 && dot_ == 256) {
        inc_y();
      }
      if (dot_ == 257) {
        v_ = (v_ & ~0x041F) | (t_ & 0x041F);
        // Sprites found on this line are drawn on the next one (OAM Y + 1).
        // The pre-render line finds none but still performs the fetches.
        eval_sprites(line_ == 261 ? -64 : line_);
      }
      if (line_ == 261 && dot_ >= 280 && dot_ <= 304) v_ = (v_ & ~0x7BE0) | (t_ & 0x7BE0);
    } else if (line_ < 240 && dot_ == 256) {
      uint8_t* out = frame_ + line_ * kWidth;
      uint8_t c = pal_[0];
      for (int x = 0; x < 256; ++x) out[x] = c;
      uint8_t* bg_out = bg_frame_ + line_ * kWidth;
      for (int x = 0; x < 256; ++x) bg_out[x] = c;
      for (int x = 0; x < 256; ++x) bg_index_[line_ * kWidth + x] = 0;
      left_clip_[line_] = false;
      line_fx_[line_] = 0;
      line_fy_[line_] = uint8_t(line_ & 7);
      line_sx_[line_] = 0;
      line_sy_[line_] = uint8_t(line_);
      for (int x = 0; x < 256; ++x) { spr_owner_[line_ * kWidth + x] = 0; spr_layer_[line_ * kWidth + x] = 0xFF; }
      for (int k = 0; k < 8; ++k) spr_over_[line_][k] = 0xFF;
      for (int i = 0; i < kSide; ++i) side_r_[line_][i] = c;
      for (int i = 0; i < kSide + 8; ++i) side_l_[line_][i] = c;
    }
  }

  if (line_ == 241 && dot_ == 1) {
    status_ |= 0x80;
    frame_done_ = true;
    frame_count_++;
    last_nt_writes_ = nt_writes_;
    nt_writes_ = 0;
    if (ctrl_ & 0x80) nmi = true;
  }
  if (nmi_line_) { nmi_line_ = false; nmi = true; }

  if (++dot_ > 340 || (line_ == 261 && odd_ && render && dot_ == 340)) {
    dot_ = 0;
    if (++line_ > 261) { line_ = 0; odd_ = !odd_; }
  }
  return nmi;
}

bool Ppu::advance(int dots) {
  bool nmi = false;
  while (dots > 0) {
    if (!nmi_line_) {
      // Next dot on this line where tick() does something.
      int next = 340;
      if (line_ < 240) next = dot_ <= 256 ? 256 : dot_ == 257 ? 257 : 340;
      else if (line_ == 241) next = dot_ <= 1 ? 1 : 340;
      else if (line_ == 261)
        next = dot_ <= 1 ? 1 : dot_ <= 256 ? 256 : dot_ == 257 ? 257 : dot_ <= 280 ? 280 : dot_ <= 304 ? dot_ : dot_ <= 339 ? 339 : 340;
      if (next > dot_) {
        const int skip = next - dot_ < dots ? next - dot_ : dots;
        dot_ += skip;
        dots -= skip;
        if (!dots) break;
      }
    }
    nmi |= tick();
    --dots;
  }
  return nmi;
}

int Ppu::quiet_dots() const {
  if (nmi_line_) return 0;
  int d = (241 - line_) * 341 + 1 - dot_;
  if (d < 0) d += 262 * 341;
  // The last line before the picture can be one dot short.
  return line_ >= 241 && d > 0 ? d - 1 : d;
}

}  // namespace apo
