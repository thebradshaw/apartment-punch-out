#pragma once
#include <cstdint>

#include "core/archive.h"
#include "core/mapper.h"

namespace apo {

// NES picture processing unit (2C02). Renders one scanline at a time while
// keeping pattern fetches in hardware order, which the MMC2/MMC4 latches need.
class Ppu {
 public:
  static constexpr int kWidth = 256;
  static constexpr int kHeight = 240;

  explicit Ppu(LatchMapper& mapper) : mapper_(&mapper) {}

  uint8_t read_reg(uint16_t addr);
  void write_reg(uint16_t addr, uint8_t v);
  void write_oam(uint8_t index, uint8_t v) { oam_[index] = v; }

  // Advances one PPU dot. Returns true at the start of vertical blank when
  // an NMI should be raised.
  bool tick();
  // Same as calling tick() that many times (true if any returned true), but
  // steps over the dots where nothing happens.
  bool advance(int dots);
  // Dots that can pass before the frame ends or an NMI is raised.
  int quiet_dots() const;

  bool frame_ready() { bool r = frame_done_; frame_done_ = false; return r; }
  // 256x240 palette indices (0-63) for the last finished frame.
  const uint8_t* frame() const { return frame_; }
  // Same frame with sprites left out; used to extend the scene for widescreen.
  const uint8_t* background() const { return bg_frame_; }
  // Background as palette entries (0-15) before colours are looked up, so a
  // fade (which changes colours, not tiles) leaves it unchanged.
  const uint8_t* background_index() const { return bg_index_; }
  // True when the leftmost 8 background pixels were hidden on this line.
  bool left_clipped(int line) const { return left_clip_[line]; }
  // Scroll fine offsets at the start of each line, to find the tile grid.
  uint8_t line_fine_x(int line) const { return line_fx_[line]; }
  uint8_t line_fine_y(int line) const { return line_fy_[line]; }
  uint64_t frame_count() const { return frame_count_; }
  // Nametable bytes written by the game during the last frame. A new screen
  // being loaded writes hundreds.
  int frame_nt_writes() const { return last_nt_writes_; }
  // Sprite table as it was at the start of the last frame, and helpers to
  // draw sprites beyond the screen edges for widescreen.
  const uint8_t* frame_oam() const { return frame_oam_; }
  bool tall_sprites() const { return ctrl_ & 0x20; }
  bool sprites_shown() const { return mask_ & 0x10; }
  // Pattern bits (2 bits per pixel, left to right) of one sprite row, and
  // the colour of a sprite pixel value.
  void sprite_row(uint8_t tile, uint8_t attr, int row, uint8_t& lo, uint8_t& hi) const;
  uint8_t sprite_color(uint8_t attr, int px) const {
    return pal_[0x10 | ((attr & 3) << 2) | px] & ((mask_ & 1) ? 0x30 : 0x3F);
  }
  // Horizontal scroll at the start of each line, 0-511 across the two
  // nametables side by side.
  uint16_t line_scroll_x(int line) const { return line_sx_[line]; }
  // Vertical position in the nametable of each line (0-239).
  uint8_t line_scroll_y(int line) const { return line_sy_[line]; }
  // Tile number at a column (0-63 across both nametables) and row (0-29).
  uint8_t tile_at(int col, int row) const { return nt_[nt_index(uint16_t(0x2000 | ((col & 32) << 5) | (row << 5) | (col & 31)))]; }
  // Which sprite drew each pixel of the frame: 0 = none, otherwise its
  // number in the sprite table plus one.
  const uint8_t* sprite_owner() const { return spr_owner_; }
  // Colours of the sprites alone, 0xFF where there are none. Includes the
  // parts the game hides behind the background, for the 3D view.
  const uint8_t* sprite_layer() const { return spr_layer_; }
  // Sprite pixels cut off by the right edge (x = 256 to 263), 0xFF = none.
  const uint8_t* sprite_overhang(int line) const { return spr_over_[line]; }
  // Background straight from the nametables just beyond the left and right
  // edges of each line (kSide pixels each), for widescreen. Columns the game
  // has not written yet hold whatever was there before. The left buffer runs
  // 8 pixels further, into the column the game may hide on the left.
  static constexpr int kSide = 96;
  const uint8_t* side_left(int line) const { return side_l_[line]; }
  const uint8_t* side_right(int line) const { return side_r_[line]; }

  void serialize(Archive& a) {
    a.io(ctrl_); a.io(mask_); a.io(status_); a.io(oam_addr_); a.io(v_); a.io(t_);
    a.io(fine_x_); a.io(w_); a.io(read_buf_); a.io(open_bus_);
    a.io(nt_); a.io(pal_); a.io(oam_);
    a.io(dot_); a.io(line_); a.io(odd_); a.io(frame_done_); a.io(frame_count_); a.io(nmi_line_);
    for (auto& s : line_spr_) { a.io(s.x); a.io(s.attr); a.io(s.lo); a.io(s.hi); a.io(s.zero); }
    a.io(line_spr_count_);
    if (a.loading()) {
      // Files and network data may be damaged; these are used as positions.
      if (dot_ < 0 || dot_ > 340 || line_ < 0 || line_ > 261 || line_spr_count_ < 0 || line_spr_count_ > 8)
        throw std::runtime_error("save state is damaged");
      fine_x_ &= 7;
    }
    if (a.compact) return;
    a.io(frame_); a.io(bg_frame_); a.io(left_clip_); a.io(line_fx_); a.io(line_fy_);
  }

 private:
  uint8_t vram_read(uint16_t addr);
  void vram_write(uint16_t addr, uint8_t v);
  uint16_t nt_index(uint16_t addr) const;
  void render_line(int line);
  void eval_sprites(int line);
  void inc_x();
  void inc_y();

  LatchMapper* mapper_;
  uint8_t ctrl_ = 0, mask_ = 0, status_ = 0, oam_addr_ = 0;
  uint16_t v_ = 0, t_ = 0;
  uint8_t fine_x_ = 0;
  bool w_ = false;
  uint8_t read_buf_ = 0;
  uint8_t open_bus_ = 0;

  uint8_t nt_[0x800] = {};
  uint8_t pal_[32] = {};
  uint8_t oam_[256] = {};

  int dot_ = 0, line_ = 261;
  bool odd_ = false;
  bool frame_done_ = false;
  uint64_t frame_count_ = 0;
  bool nmi_line_ = false;

  // Sprites prepared for the current line.
  struct LineSprite { uint8_t x, attr, lo, hi; bool zero; uint8_t owner; };
  LineSprite line_spr_[8] = {};
  int line_spr_count_ = 0;

  uint8_t frame_[kWidth * kHeight] = {};
  uint8_t bg_frame_[kWidth * kHeight] = {};
  bool left_clip_[kHeight] = {};
  uint8_t line_fx_[kHeight] = {};
  uint8_t line_fy_[kHeight] = {};
  // Derived each frame, not saved.
  uint16_t line_sx_[kHeight] = {};
  uint8_t line_sy_[kHeight] = {};
  uint8_t bg_index_[kWidth * kHeight] = {};
  uint8_t spr_owner_[kWidth * kHeight] = {};
  uint8_t spr_layer_[kWidth * kHeight] = {};
  uint8_t spr_over_[kHeight][8] = {};
  // Sprites as they were when the frame was drawn.
  uint8_t frame_oam_[256] = {};
  uint8_t side_l_[kHeight][kSide + 8] = {};
  int nt_writes_ = 0, last_nt_writes_ = 0;
  uint8_t side_r_[kHeight][kSide] = {};
  void render_sides(int line, uint16_t v0, uint8_t fine_x);
};

}  // namespace apo
