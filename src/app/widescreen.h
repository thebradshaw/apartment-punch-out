#pragma once
#include <cstdint>
#include <unordered_map>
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
// For each position in a repeat, the most common tile is used, so something
// unique in the middle (a portrait, a referee) is never copied outwards.
// In patterned bands (the crowd and ropes), odd tiles at the very edges of
// the original picture (ring posts, side stands) are replaced by the band.
// Sprites are never copied, and stay drawn on top.
class WideExtender {
 public:
  // Writes the extension into canvas (canvas_w x 240), leaving the middle
  // 256 columns alone.
  void extend(const Ppu& ppu, uint8_t* canvas, int canvas_w);

  // Lets screens with fixed content opt out of edge replacement later.
  bool replace_edges = true;

 private:
  static constexpr int kCols = 33;
  struct Row {
    int y0 = 0, h = 0, fx = 0;
    bool clipped = false;
    uint64_t id[kCols] = {};
    bool valid[kCols] = {};
    int period = 0;  // 0 = none
    bool clean = false;  // the period fits almost every tile in the row
    // Most common tile for each position within the period, and a column
    // that shows it nearest each edge.
    // Worked out separately for each side, and on a tie the tile nearest
    // that edge wins, so the extension continues what is at the edge.
    uint64_t mode_id_l[16] = {}, mode_id_r[16] = {};
    int mode_left[16] = {}, mode_right[16] = {};
    bool replace[kCols] = {};
  };
  void compute_modes(Row& r);
  void apply_memory(int ri, Row& r);

  // What each row looked like when its pattern was last read clearly, keyed
  // by the tiles at its outer edges (which stay put while the scene does).
  // When the opponent or a punch covers the band, the remembered pattern is
  // used, so the sides don't flicker back to the posts.
  struct Memory {
    int period = 0;
    int score = 0;  // how many on-screen tiles agreed with this reading
    uint64_t id_l[16] = {}, id_r[16] = {};
    // Edge tiles that were replaced in that reading (the posts). Kept with
    // it, so an opponent leaning towards the side is never painted over.
    bool has_replace = false;
    bool replace[kCols] = {};
  };
  uint64_t row_sig_[32] = {};
  // How many frames each tile has stayed the same.
  static constexpr int kSteadyFrames = 20;
  uint64_t last_id_[32][kCols] = {};
  int stable_[32][kCols] = {};
  bool row_stored_[32] = {};
  std::unordered_map<uint64_t, Memory> memory_[32];

  bool consistent(const Row& r, int c, bool left_side) const;
  // Finds an on-screen tile (row index, column) to stand in for (ri, c).
  void resolve(int ri, int c, int& out_r, int& out_c) const;
  void find_lattice();
  // Scenes that scroll sideways (the training run by the river) already have
  // the real scenery beyond the screen edges in the game's nametables. Once
  // a scene is seen scrolling steadily, the sides are drawn straight from
  // there until the next screen is loaded.
  bool track_scroll(const Ppu& ppu);
  void extend_sprite_chains(const Ppu& ppu, uint8_t* canvas, int canvas_w, int margin);
  uint16_t prev_sx_[240] = {};
  int scroll_frames_ = 0;
  bool scroll_scene_ = false;

  std::vector<Row> rows_;
  int row_of_line_[240] = {};
  int lat_v_ = 0, lat_s_ = 0;  // rows down, tiles across; v = 0 means none
  const uint8_t* bg_ = nullptr;
};

}  // namespace apo
