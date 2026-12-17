#include "app/widescreen.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>

namespace apo {

namespace {
uint64_t fnv(uint64_t h, uint8_t b) { return (h ^ b) * 1099511628211ull; }
}

bool WideExtender::consistent(const Row& r, int c) const {
  if (!r.valid[c]) return false;
  const int p = r.period;
  if (!p) return true;
  if (c + p < kCols && r.valid[c + p] && r.id[c + p] == r.id[c]) return true;
  if (c - p >= 0 && r.valid[c - p] && r.id[c - p] == r.id[c]) return true;
  return false;
}

void WideExtender::resolve(int ri, int c, int& out_r, int& out_c) const {
  const Row& r = rows_[ri];
  out_r = ri;
  if (c >= 0 && c < kCols && r.valid[c]) { out_c = c; return; }
  const int dir = c < 0 ? 1 : -1;  // step towards the middle

  if (r.period) {
    int first_valid = -1;
    for (int k = 1; k < 64; ++k) {
      int cc = c + dir * k * r.period;
      if (cc < 0 || cc >= kCols) { if ((dir > 0 && cc >= kCols) || (dir < 0 && cc < 0)) break; continue; }
      if (!r.valid[cc]) continue;
      if (first_valid < 0) first_valid = cc;
      if (consistent(r, cc)) { out_c = cc; return; }
    }
    if (first_valid >= 0) { out_c = first_valid; return; }
  }

  if (lat_v_) {
    // Borrow from the nearest row (same height) that has its own period,
    // shifting the column along the screen's repeat direction.
    for (int k = 1; k < 30; ++k) {
      for (int sgn : {1, -1}) {
        int rr = ri + sgn * k * lat_v_;
        if (rr < 0 || rr >= int(rows_.size())) continue;
        const Row& o = rows_[rr];
        if (!o.period || o.h != r.h) continue;
        int cc = c + sgn * k * lat_s_;
        // Resolve within that row (one level only).
        const int d2 = cc < 0 ? 1 : -1;
        int first_valid = -1;
        if (cc >= 0 && cc < kCols && o.valid[cc]) { out_r = rr; out_c = cc; return; }
        for (int j = 1; j < 64; ++j) {
          int c2 = cc + d2 * j * o.period;
          if ((d2 > 0 && c2 >= kCols) || (d2 < 0 && c2 < 0)) break;
          if (c2 < 0 || c2 >= kCols || !o.valid[c2]) continue;
          if (first_valid < 0) first_valid = c2;
          if (consistent(o, c2)) { out_r = rr; out_c = c2; return; }
        }
        if (first_valid >= 0) { out_r = rr; out_c = first_valid; return; }
      }
    }
  }

  // Borrow from the nearest patterned row whose edge tile matches ours,
  // e.g. grid rows above and below a logo.
  {
    int edge = -1;
    if (dir > 0) { for (int cc = 0; cc < kCols; ++cc) if (r.valid[cc]) { edge = cc; break; } }
    else { for (int cc = kCols - 1; cc >= 0; --cc) if (r.valid[cc]) { edge = cc; break; } }
    if (edge >= 0) {
      for (int k = 1; k < int(rows_.size()); ++k) {
        for (int sgn : {-1, 1}) {
          int rr = ri + sgn * k;
          if (rr < 0 || rr >= int(rows_.size())) continue;
          const Row& o = rows_[rr];
          if (!o.period || o.h != r.h || !o.valid[edge] || o.id[edge] != r.id[edge]) continue;
          int cc = c;
          const int d2 = cc < 0 ? 1 : -1;
          for (int j = 1; j < 64; ++j) {
            int c2 = cc + d2 * j * o.period;
            if ((d2 > 0 && c2 >= kCols) || (d2 < 0 && c2 < 0)) break;
            if (c2 < 0 || c2 >= kCols) continue;
            if (consistent(o, c2)) { out_r = rr; out_c = c2; return; }
          }
        }
      }
    }
  }

  // No pattern: repeat the outermost visible tile.
  if (dir > 0) { for (int cc = 0; cc < kCols; ++cc) if (r.valid[cc]) { out_c = cc; return; } }
  else { for (int cc = kCols - 1; cc >= 0; --cc) if (r.valid[cc]) { out_c = cc; return; } }
  out_c = -1;
}

void WideExtender::find_lattice() {
  lat_v_ = lat_s_ = 0;
  int best = 0;
  for (int v = 1; v <= 6 && !lat_v_; ++v) {
    for (int s = -8; s <= 8; ++s) {
      int considered = 0, match = 0;
      for (size_t ri = 0; ri + v < rows_.size(); ++ri) {
        const Row& a = rows_[ri];
        const Row& b = rows_[ri + v];
        if (a.h != 8 || b.h != 8) continue;
        for (int c = 0; c + 1 < kCols; ++c) {
          int cs = c + s;
          if (cs < 0 || cs >= kCols || !a.valid[c] || !a.valid[c + 1] || !b.valid[cs]) continue;
          if (a.id[c] == a.id[c + 1]) continue;  // only count tiles with detail
          considered++;
          if (a.id[c] == b.id[cs]) match++;
        }
      }
      if (considered >= 24 && match * 4 >= considered * 3 && match > best) {
        best = match;
        lat_v_ = v;
        lat_s_ = s;
      }
    }
  }
}

void WideExtender::extend(const Ppu& ppu, uint8_t* canvas, int canvas_w) {
  const int margin = (canvas_w - 256) / 2;
  if (margin <= 0) return;
  bg_ = ppu.background();

  // 1. Split the screen into tile rows using the scroll's fine Y.
  rows_.clear();
  for (int y = 0; y < 240; ++y) {
    bool start = rows_.empty() || ppu.line_fine_y(y) == 0 || rows_.back().h >= 8 ||
                 ppu.line_fine_x(y) != rows_.back().fx;
    if (start) {
      Row r;
      r.y0 = y;
      r.fx = ppu.line_fine_x(y);
      r.clipped = ppu.left_clipped(y);
      rows_.push_back(r);
    }
    rows_.back().h++;
    row_of_line_[y] = int(rows_.size()) - 1;
  }

  // 2. Identify each fully visible tile by its pixels.
  for (Row& r : rows_) {
    for (int c = 0; c < kCols; ++c) {
      int x0 = c * 8 - r.fx;
      r.valid[c] = x0 >= (r.clipped ? 8 : 0) && x0 + 7 <= 255;
      if (!r.valid[c]) continue;
      uint64_t h = 1469598103934665603ull;
      for (int i = 0; i < r.h; ++i)
        for (int j = 0; j < 8; ++j) h = fnv(h, bg_[(r.y0 + i) * 256 + x0 + j]);
      r.id[c] = h;
    }

    // 3. Find the row's horizontal period, counting only tiles with detail.
    r.period = 0;
    std::unordered_map<uint64_t, int> counts;
    int nvalid = 0, top = 0;
    for (int c = 0; c < kCols; ++c)
      if (r.valid[c]) { nvalid++; top = std::max(top, ++counts[r.id[c]]); }
    if (nvalid && top * 4 >= nvalid * 3) { r.period = 1; continue; }  // mostly one tile
    auto score = [&](int p, int& considered, int& match) {
      considered = match = 0;
      for (int c = 0; c + p < kCols; ++c) {
        if (!r.valid[c] || !r.valid[c + 1] || !r.valid[c + p]) continue;
        if (r.id[c] == r.id[c + 1]) continue;  // only tiles with detail
        considered++;
        if (r.id[c] == r.id[c + p]) match++;
      }
    };
    for (int p = 2; p <= 16 && !r.period; ++p) {
      int considered, match;
      score(p, considered, match);
      // Needs enough evidence for its length, so a long period can't come
      // from a couple of chance matches.
      if (considered >= 3 && match >= std::max(2, p / 2) && match * 10 >= considered * 6) r.period = p;
    }
    // A logo over a grid can make a multiple of the true period look best
    // (e.g. 15 for a 3-tile grid). Prefer a divisor that still fits often.
    for (int d = 2; d < r.period; ++d) {
      if (r.period % d) continue;
      int considered, match;
      score(d, considered, match);
      if (considered >= 3 && match >= 2 && match * 10 >= considered * 3) { r.period = d; break; }
    }
  }

  // Rows next to a clearly patterned band (the crowd between the ropes) get
  // a looser test, so the whole band continues rather than its ends.
  std::vector<int> weak(rows_.size(), 0);
  for (size_t ri = 0; ri < rows_.size(); ++ri) {
    Row& r = rows_[ri];
    if (r.period) continue;
    bool near_band = false;
    for (int d = -2; d <= 2; ++d) {
      int o = int(ri) + d;
      if (d && o >= 0 && o < int(rows_.size()) && rows_[o].period >= 2) near_band = true;
    }
    if (!near_band) continue;
    int best_p = 0, best_m = 0;
    for (int p = 2; p <= 16; ++p) {
      int considered = 0, match = 0;
      for (int c = 0; c + p < kCols; ++c) {
        if (!r.valid[c] || !r.valid[c + 1] || !r.valid[c + p] || r.id[c] == r.id[c + 1]) continue;
        considered++;
        if (r.id[c] == r.id[c + p]) match++;
      }
      if (considered >= 4 && match >= 3 && match * 10 >= considered * 4 && match > best_m) {
        best_m = match;
        best_p = p;
      }
    }
    weak[ri] = best_p;
  }
  for (size_t ri = 0; ri < rows_.size(); ++ri)
    if (weak[ri]) rows_[ri].period = weak[ri];

  find_lattice();

  // 4. Fill each extension pixel from the tile chosen for its position.
  for (int y = 0; y < 240; ++y) {
    const int ri = row_of_line_[y];
    const Row& r = rows_[ri];
    const int line = y - r.y0;
    uint8_t* out = canvas + size_t(y) * canvas_w;
    int cached_c = 1 << 30, src_r = 0, src_c = 0;
    // When the game hides its leftmost 8 pixels, fill them as well so the
    // widescreen picture has no blank strip.
    const int left_fill = r.clipped ? margin + 8 : margin;
    for (int side = 0; side < 2; ++side) {
      const int count = side == 0 ? left_fill : margin;
      for (int i = 0; i < count; ++i) {
        int x = side == 0 ? -margin + i : 256 + i;  // position relative to the original picture
        int t = x + r.fx;
        int c = t >= 0 ? t / 8 : -((-t + 7) / 8);
        int px = t - c * 8;
        if (c != cached_c) { resolve(ri, c, src_r, src_c); cached_c = c; }
        uint8_t color;
        if (src_c < 0) {
          color = bg_[y * 256 + (side == 0 ? 0 : 255)];
        } else {
          const Row& s = rows_[src_r];
          int sy = s.y0 + (line % s.h);
          color = bg_[sy * 256 + src_c * 8 - s.fx + px];
        }
        out[x + margin] = color;
      }
    }
  }
}

}  // namespace apo
