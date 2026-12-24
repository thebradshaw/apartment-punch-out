#pragma once
#include <cstdint>
#include <vector>

#include "core/ppu.h"

namespace apo {

// Draws the ring in widescreen from what the game's own tile map says is
// where, rather than guessing from the picture.
//
// Every fight uses one layout, 32 tiles wide, starting at column 54 of the
// 64-column map: score boxes on a wall (rows 0-5), the crowd behind the
// ropes (rows 6-9) with a ring post at each end, and the mat below. The
// opponent is drawn with sprites and the referee and Mac are tiles on the
// mat, so the wall and crowd rows are never covered by anyone.
//
// Because pixels are looked up by map position, a screen shake that slides
// the picture a few pixels can't bring unused parts of the map into view.
class RingView {
 public:
  // Returns false, drawing nothing, when the ring is not on screen.
  bool draw(const Ppu& ppu, uint8_t* canvas, int canvas_w);
  // After draw() returned true: the same picture without its sprites, and
  // the mat's plain colour on each line (-1 above the mat).
  const std::vector<uint8_t>& layer() const { return layer_; }
  int mat(int line) const { return mat_[line]; }

 private:
  static constexpr int kSpan = 256 + 2 * Ppu::kSide;
  static bool on_screen(const Ppu& ppu);

  // The referee is a block of mat tiles that the game deletes as soon as he
  // passes the edge of the NES picture (and creates just inside it when he
  // comes in). These let him finish the walk to the widescreen edge.
  static constexpr int kRefW = 72, kRefTop = 14 * 8, kRefH = 10 * 8;
  struct RefFrame {
    bool present = false;
    int x = 0, w = 0;               // picture position and width in pixels
    uint8_t px[kRefH][kRefW] = {};  // 0xFF = mat
  };
  static constexpr int kCycle = 8;  // two steps of his walk, 16 pixels
  void track_referee(const Ppu& ppu, int margin);
  void blit_referee(const RefFrame& r, int dx, uint8_t* layer, int margin) const;

  RefFrame hist_[kCycle];
  int hist_n_ = 0;        // frames recorded since he appeared
  RefFrame ref_;          // this frame
  int exit_t_ = -1;       // frames since he was deleted, -1 = not leaving
  int enter_from_ = 0;    // extra distance still to cover when coming in
  uint64_t last_frame_ = 0;

  int mat_[240] = {};
  std::vector<uint8_t> layer_;  // background with everything but sprites
};

}  // namespace apo
