#pragma once
#include <cstdint>
#include <vector>

#include "core/ppu.h"

namespace apo {

// Fills the area beyond the original 256 pixels by continuing each screen's
// own background patterns, working on 8x8 tiles rather than pixels:
//  1. A tile row that repeats (period P tiles) is continued with that period,
//     taking tiles from the repeating part rather than the screen edges.
//  2. Rows interrupted by something unique (a portrait, a logo) borrow from
//     a nearby row, using the screen's diagonal or vertical repeat (for
//     example rows that shift one tile each line).
//  3. Rows with no pattern at all repeat their outermost tile.
// Sprites are never copied into the extension.
class WideExtender {
 public:
  // Writes the extension into canvas (canvas_w x 240), leaving the middle
  // 256 columns alone.
  void extend(const Ppu& ppu, uint8_t* canvas, int canvas_w);

 private:
  static constexpr int kCols = 33;
  struct Row {
    int y0 = 0, h = 0, fx = 0;
    bool clipped = false;
    uint64_t id[kCols] = {};
    bool valid[kCols] = {};
    int period = 0;  // 0 = none
  };

  bool consistent(const Row& r, int c) const;
  // Finds an on-screen tile (row index, column) to stand in for (ri, c).
  void resolve(int ri, int c, int& out_r, int& out_c) const;
  void find_lattice();

  std::vector<Row> rows_;
  int row_of_line_[240] = {};
  int lat_v_ = 0, lat_s_ = 0;  // rows down, tiles across; v = 0 means none
  const uint8_t* bg_ = nullptr;
};

}  // namespace apo
