#include "app/widescreen.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace apo {

namespace {
uint64_t fnv(uint64_t h, uint8_t b) { return (h ^ b) * 1099511628211ull; }
}

bool WideExtender::consistent(const Row& r, int c, bool left_side) const {
  if (!r.valid[c]) return false;
  if (!r.period) return true;
  return r.id[c] == (left_side ? r.mode_id_l : r.mode_id_r)[c % r.period];
}

void WideExtender::compute_modes(Row& r) {
  const int p = r.period;
  if (!p) return;
  for (int ph = 0; ph < p; ++ph) {
    std::vector<int> cols;
    for (int c = ph; c < kCols; c += p)
      if (r.valid[c]) cols.push_back(c);
    std::unordered_map<uint64_t, int> counts;
    int best_n = 0;
    for (int c : cols) best_n = std::max(best_n, ++counts[r.id[c]]);
    for (int side = 0; side < 2; ++side) {
      // The most common tile for this position; on a tie, the one that
      // appears nearest this side's edge, so the extension continues what
      // is at the edge rather than something in the middle.
      int best_col = -1;
      uint64_t best = 0;
      const int n = int(cols.size());
      for (int k = 0; k < n; ++k) {
        int c = cols[side == 0 ? k : n - 1 - k];
        if (counts[r.id[c]] == best_n) { best = r.id[c]; best_col = c; break; }
      }
      // An irregular row on a screen without a diagonal repeat (the crowd):
      // every tile differs. Take the one about a quarter of the way in, away
      // from both the posts at the edge and the opponent in the middle.
      if (best_n == 1 && !lat_v_ && n) {
        const int target = side == 0 ? 6 : kCols - 1 - 6;
        int bestd = 1 << 30;
        for (int c : cols) {
          int d = std::abs(c - target);
          if (d < bestd) { bestd = d; best_col = c; best = r.id[c]; }
        }
      }
      if (side == 0) { r.mode_id_l[ph] = best; r.mode_left[ph] = best_col; }
      else { r.mode_id_r[ph] = best; r.mode_right[ph] = best_col; }
    }
  }
}

void WideExtender::resolve(int ri, int c, int& out_r, int& out_c) const {
  const Row& r = rows_[ri];
  out_r = ri;
  if (c >= 0 && c < kCols && r.valid[c]) { out_c = c; return; }
  const int dir = c < 0 ? 1 : -1;  // step towards the middle

  auto own_period = [&]() {
    if (!r.period) return false;
    const int ph = ((c % r.period) + r.period) % r.period;
    int cc = dir > 0 ? r.mode_left[ph] : r.mode_right[ph];
    if (cc < 0) return false;
    out_c = cc;
    return true;
  };
  // A row whose own repeat is interrupted (a portrait, a box) follows the
  // screen's diagonal or vertical repeat from a clean row instead.
  if ((r.clean || !lat_v_) && own_period()) return;

  if (lat_v_) {
    // Borrow from the nearest row (same height) that has its own period,
    // shifting the column along the screen's repeat direction.
    for (int k = 1; k < 30; ++k) {
      for (int sgn : {1, -1}) {
        int rr = ri + sgn * k * lat_v_;
        if (rr < 0 || rr >= int(rows_.size())) continue;
        const Row& o = rows_[rr];
        if (!o.period || !o.clean || o.h != r.h) continue;
        int cc = c + sgn * k * lat_s_;
        if (cc >= 0 && cc < kCols && o.valid[cc]) { out_r = rr; out_c = cc; return; }
        const int ph = ((cc % o.period) + o.period) % o.period;
        int c2 = cc < 0 ? o.mode_left[ph] : o.mode_right[ph];
        if (c2 >= 0) { out_r = rr; out_c = c2; return; }
      }
    }
  }

  if (own_period()) return;

  // The wall beside the score boxes: the same tile at both outer edges, or
  // twice at this edge, is the wall's own texture for this row. Continue it
  // rather than borrowing the plainer wall from another row.
  if (!r.period) {
    int lo = -1, hi = -1;
    for (int cc = 0; cc < kCols; ++cc) if (r.valid[cc]) { lo = cc; break; }
    for (int cc = kCols - 1; cc >= 0; --cc) if (r.valid[cc]) { hi = cc; break; }
    if (lo >= 0 && hi > lo + 1) {
      const int e = dir > 0 ? lo : hi, in = e + dir;
      if (r.id[lo] == r.id[hi] || (r.valid[in] && r.id[in] == r.id[e])) { out_c = e; return; }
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
          const int ph = ((c % o.period) + o.period) % o.period;
          int c2 = dir > 0 ? o.mode_left[ph] : o.mode_right[ph];
          if (c2 >= 0) { out_r = rr; out_c = c2; return; }
        }
      }
    }
  }

  // No pattern. Look near the edge for a tile that repeats beside itself
  // (a wall texture), not a one-off like the edge of a score box.
  // Three in a row, so two equal digits on the round clock ("1:11") don't
  // count as a texture.
  for (int k = 0; k < 8; ++k) {
    int cc = dir > 0 ? k : kCols - 1 - k;
    int o1 = cc + dir, o2 = cc + 2 * dir;
    if (o2 < 0 || o2 >= kCols || !r.valid[cc] || !r.valid[o1] || !r.valid[o2]) continue;
    if (r.id[o1] == r.id[cc] && r.id[o2] == r.id[cc]) { out_c = cc; return; }
  }
  // Otherwise take the texture from the nearest clean row of one repeating
  // tile above or below (the wall above the score boxes).
  for (int k = 1; k < int(rows_.size()); ++k) {
    for (int sgn : {-1, 1}) {
      int rr = ri + sgn * k;
      if (rr < 0 || rr >= int(rows_.size())) continue;
      const Row& o = rows_[rr];
      if (o.period != 1 || !o.clean || o.h != r.h) continue;
      int c2 = dir > 0 ? o.mode_left[0] : o.mode_right[0];
      if (c2 >= 0) { out_r = rr; out_c = c2; return; }
    }
  }
  // Last resort: repeat the outermost visible tile.
  if (dir > 0) { for (int cc = 0; cc < kCols; ++cc) if (r.valid[cc]) { out_c = cc; return; } }
  else { for (int cc = kCols - 1; cc >= 0; --cc) if (r.valid[cc]) { out_c = cc; return; } }
  out_c = -1;
}

void WideExtender::apply_memory(int ri, Row& r) {
  if (ri >= 32) return;
  // Signature: the two outermost visible tiles on each side, plus geometry.
  uint64_t sig = 1469598103934665603ull;
  auto mix = [&](uint64_t v) { sig = (sig ^ v) * 1099511628211ull; };
  mix(uint64_t(r.h) | (uint64_t(r.fx) << 8));
  int seen = 0;
  for (int c = 0; c < kCols && seen < 2; ++c) if (r.valid[c]) { mix(r.id[c]); seen++; }
  seen = 0;
  for (int c = kCols - 1; c >= 0 && seen < 2; --c) if (r.valid[c]) { mix(r.id[c]); seen++; }

  auto& mem = memory_[ri];
  if (mem.size() > 64) mem.clear();
  row_sig_[ri] = sig;
  row_stored_[ri] = false;
  auto it = mem.find(sig);
  const bool fresh_ok = r.period > 0;
  if (fresh_ok) {
    // How well this frame's reading is supported: tiles matching the chosen
    // tile for their position. The opponent or a knocked-down body covering
    // the crowd lowers it, so a poor reading never replaces a good one.
    int score = 0;
    for (int c = 0; c < kCols; ++c)
      if (r.valid[c] && (r.id[c] == r.mode_id_l[c % r.period] || r.id[c] == r.mode_id_r[c % r.period])) score++;
    // A longer repeat always "matches" more tiles, so it pays for its length;
    // otherwise a 16-tile reading would beat the true 4-tile one.
    score -= 2 * r.period;
    bool store = it == mem.end() || it->second.period == 0 || score > it->second.score ||
                 (r.period < it->second.period && it->second.period % r.period == 0 && score * 4 >= it->second.score * 3);
    if (store) {
      Memory m;
      m.period = r.period;
      m.score = score;
      for (int ph = 0; ph < r.period; ++ph) { m.id_l[ph] = r.mode_id_l[ph]; m.id_r[ph] = r.mode_id_r[ph]; }
      it = mem.insert_or_assign(sig, m).first;
      row_stored_[ri] = true;
    }
  }
  if (it == mem.end() || it->second.period == 0) return;

  // Use the remembered pattern, finding where its tiles are on screen now.
  const Memory& m = it->second;
  const int fresh_period = r.period;
  int fresh_l[16], fresh_r[16];
  for (int ph = 0; ph < 16; ++ph) { fresh_l[ph] = r.mode_left[ph]; fresh_r[ph] = r.mode_right[ph]; }
  r.period = m.period;
  for (int ph = 0; ph < m.period; ++ph) {
    r.mode_id_l[ph] = m.id_l[ph];
    r.mode_id_r[ph] = m.id_r[ph];
    r.mode_left[ph] = r.mode_right[ph] = -1;
    for (int c = ph; c < kCols; c += m.period)
      if (r.valid[c] && r.id[c] == m.id_l[ph]) { r.mode_left[ph] = c; break; }
    for (int c = ph + ((kCols - 1 - ph) / m.period) * m.period; c >= 0; c -= m.period)
      if (r.valid[c] && r.id[c] == m.id_r[ph]) { r.mode_right[ph] = c; break; }
    // Tiles recoloured (a crowd flash): fall back to this frame's reading.
    if (fresh_period == m.period) {
      if (r.mode_left[ph] < 0) r.mode_left[ph] = fresh_l[ph];
      if (r.mode_right[ph] < 0) r.mode_right[ph] = fresh_r[ph];
    }
  }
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

bool WideExtender::track_scroll(const Ppu& ppu) {
  // A new screen being loaded (hundreds of nametable writes) ends the scene.
  if (ppu.frame_nt_writes() >= 256) { scroll_scene_ = false; scroll_frames_ = 0; }
  int ahead = 0, back = 0, bands = 1;
  for (int y = 0; y < 240; ++y) {
    const int sx = ppu.line_scroll_x(y);
    if (y && sx != ppu.line_scroll_x(y - 1)) bands++;
    const int d = ((sx - prev_sx_[y] + 768) & 511) - 256;
    prev_sx_[y] = uint16_t(sx);
    if (d > 0 && d <= 16) ahead++;
    else if (d < 0 && d >= -16) back++;
  }
  // Steady movement in one direction over several frames, with layers
  // moving at different speeds (the skyline, river, fence and path). A
  // screen shake goes both ways, and the ring floor shifting under the
  // fighters is a single layer, so neither counts.
  // (A line or two right at a layer split can land either side by timing.)
  const int major = std::max(ahead, back), minor = std::min(ahead, back);
  if (minor * 4 > major || bands < 5) scroll_frames_ = 0;
  else if (major >= 8) scroll_frames_++;
  if (scroll_frames_ >= 3) scroll_scene_ = true;
  return scroll_scene_;
}

void WideExtender::extend_sprite_chains(const Ppu& ppu, uint8_t* canvas, int canvas_w, int margin) {
  // Scenery drawn with sprites (the fence posts by the river) is a row of
  // identical sprites evenly spaced around the whole 256-pixel width. On the
  // NES they pop in and out at the screen edges; continue the row into the
  // sides so they scroll in from the far left and out at the far right.
  if (!ppu.sprites_shown()) return;
  const uint8_t* oam = ppu.frame_oam();
  const int h = ppu.tall_sprites() ? 16 : 8;
  bool used[64] = {};
  for (int i = 0; i < 64; ++i) {
    if (used[i] || oam[i * 4] >= 0xEF) continue;
    int members[64], n = 0;
    for (int j = i; j < 64; ++j)
      if (!used[j] && oam[j * 4] == oam[i * 4] && oam[j * 4 + 1] == oam[i * 4 + 1] &&
          oam[j * 4 + 2] == oam[i * 4 + 2])
        members[n++] = j;
    if (n < 4) continue;
    int xs[64];
    for (int k = 0; k < n; ++k) xs[k] = oam[members[k] * 4 + 3];
    std::sort(xs, xs + n);
    const int step = 256 / n;
    if (step * n != 256 || step < 8) continue;
    bool even = true;
    for (int k = 1; k < n && even; ++k) even = xs[k] - xs[k - 1] == step;
    if (!even) continue;
    for (int k = 0; k < n; ++k) used[members[k]] = true;

    const uint8_t tile = oam[i * 4 + 1], attr = oam[i * 4 + 2];
    if (attr & 0x20) continue;  // behind the background; leave it
    const int top = oam[i * 4] + 1;
    for (int row = 0; row < h; ++row) {
      const int y = top + row;
      if (y < 0 || y >= 240) continue;
      uint8_t lo, hi;
      ppu.sprite_row(tile, attr, row, lo, hi);
      uint8_t* out = canvas + size_t(y) * canvas_w + margin;  // x = 0 at the picture's left
      const bool clip = ppu.left_clipped(y);
      // Every position of the chain from the far left to the far right.
      for (int x0 = xs[0] - step * ((xs[0] + margin + 7) / step + 1); x0 < 256 + margin; x0 += step) {
        for (int px = 0; px < 8; ++px) {
          const int x = x0 + px;
          // Only where the NES itself could not show it.
          if (x >= 0 && x < 256 && !(clip && x < 8)) continue;
          if (x < -margin || x >= 256 + margin) continue;
          const int v = ((lo >> (7 - px)) & 1) | (((hi >> (7 - px)) & 1) << 1);
          if (v) out[x] = ppu.sprite_color(attr, v);
        }
      }
    }
  }
}

void WideExtender::extend(const Ppu& ppu, uint8_t* canvas, int canvas_w) {
  const int margin = (canvas_w - 256) / 2;
  const bool scrolling = track_scroll(ppu);
  if (margin <= 0) return;
  bg_ = ppu.background();

  if (scrolling && margin <= Ppu::kSide) {
    for (int y = 0; y < 240; ++y) {
      uint8_t* out = canvas + size_t(y) * canvas_w;
      const uint8_t* l = ppu.side_left(y);
      const uint8_t* r = ppu.side_right(y);
      for (int i = 0; i < margin; ++i) out[i] = l[Ppu::kSide - margin + i];
      if (ppu.left_clipped(y))
        for (int i = 0; i < 8; ++i) out[margin + i] = l[Ppu::kSide + i];
      for (int i = 0; i < margin; ++i) out[margin + 256 + i] = r[i];
    }
    extend_sprite_chains(ppu, canvas, canvas_w, margin);
    return;
  }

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
  const uint8_t* idx = ppu.background_index();
  for (Row& r : rows_) {
    for (int c = 0; c < kCols; ++c) {
      int x0 = c * 8 - r.fx;
      r.valid[c] = x0 >= (r.clipped ? 8 : 0) && x0 + 7 <= 255;
      if (!r.valid[c]) continue;
      uint64_t h = 1469598103934665603ull;
      // Palette entries rather than colours, so fades and flashes don't make
      // a tile look new (the crowd memory would be lost mid-fade).
      for (int i = 0; i < r.h; ++i)
        for (int j = 0; j < 8; ++j) h = fnv(h, idx[(r.y0 + i) * 256 + x0 + j]);
      r.id[c] = h;
    }
    const int ri = int(&r - rows_.data());
    if (ri < 32) {
      for (int c = 0; c < kCols; ++c) {
        if (r.valid[c] && r.id[c] == last_id_[ri][c]) stable_[ri][c]++;
        else stable_[ri][c] = 0;
        last_id_[ri][c] = r.valid[c] ? r.id[c] : 0;
      }
    }

    // 3. Find the row's horizontal period, counting only tiles with detail.
    r.period = 0;
    std::unordered_map<uint64_t, int> counts;
    int nvalid = 0, top = 0;
    for (int c = 0; c < kCols; ++c)
      if (r.valid[c]) { nvalid++; top = std::max(top, ++counts[r.id[c]]); }
    r.clean = false;
    if (nvalid && top * 4 >= nvalid * 3) { r.period = 1; r.clean = top * 10 >= nvalid * 9; continue; }  // mostly one tile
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
      if (considered >= 3 && match >= std::max(2, p / 2) && match * 10 >= considered * 6) {
        r.period = p;
        r.clean = match * 10 >= considered * 9;
      }
    }
    // A logo over a grid can make a multiple of the true period look best
    // (e.g. 15 for a 3-tile grid). Prefer a divisor that still fits often.
    for (int d = 2; d < r.period; ++d) {
      if (r.period % d) continue;
      int considered, match;
      score(d, considered, match);
      if (considered >= 3 && match >= 2 && match * 10 >= considered * 3) {
        r.period = d;
        r.clean = match * 10 >= considered * 9;
        break;
      }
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
  for (Row& r : rows_) compute_modes(r);
  for (size_t ri = 0; ri < rows_.size(); ++ri) apply_memory(int(ri), rows_[ri]);

  // In patterned bands, replace the odd tiles at the very edges of the
  // original picture (ring posts, side stands) with the band's own tiles.
  // Rows just under a band (the ring's corner lines on the floor) too.
  for (size_t ri = 0; ri < rows_.size(); ++ri) {
    Row& r = rows_[ri];
    for (int c = 0; c < kCols; ++c) r.replace[c] = false;
    if (!replace_edges || !r.period) continue;
    bool band = r.period >= 2;
    if (!band) {
      for (int d = 1; d <= 3 && !band; ++d)
        if (int(ri) - d >= 0 && rows_[ri - d].period >= 2) band = true;
    }
    if (!band) continue;
    bool under[kCols] = {};
    if (r.period == 1) {
      // Under the band the outer columns are where the posts stood; their
      // turnbuckle sprites can poke out onto the mat, so clear them too.
      // The mat is one plain tile, so this is always safe, whatever the
      // memory below decides.
      for (int side = 0; side < 2; ++side) {
        int marked = 0;
        for (int k = 0; k < kCols && marked < 2; ++k) {
          int c = side == 0 ? k : kCols - 1 - k;
          under[c] = true;
          if (r.valid[c]) { r.replace[c] = true; marked++; }
        }
      }
    }
    const int kMaxRun = 4;  // the posts are at most 4 tiles wide
    for (int side = 0; side < 2; ++side) {
      int run = 0;
      for (int k = 0; k < kCols && run < kMaxRun; ++k) {
        int c = side == 0 ? k : kCols - 1 - k;
        if (!r.valid[c]) continue;
        if (consistent(r, c, side == 0)) break;
        r.replace[c] = true;
        run++;
      }
    }
    // A column only partly on screen (when the picture is scrolled by a few
    // pixels) goes with its neighbour, so no sliver of a post is left.
    for (int side = 0; side < 2; ++side) {
      int outer = -1;
      for (int k = 0; k < kCols; ++k) {
        int c = side == 0 ? k : kCols - 1 - k;
        if (r.valid[c]) { outer = c; break; }
      }
      if (outer < 0 || !r.replace[outer]) continue;
      for (int c = side == 0 ? 0 : outer + 1; side == 0 ? c < outer : c < kCols; ++c) r.replace[c] = true;
    }
    // The opponent is drawn with background tiles, so when he leans or
    // celebrates towards a side his tiles look just like a post. Use the
    // edge columns found in the row's best reading instead, when there is one.
    if (ri < 32) {
      auto it = memory_[ri].find(row_sig_[ri]);
      if (it != memory_[ri].end()) {
        Memory& m = it->second;
        // Posts stand still; the opponent never holds a frame for long. Only
        // a reading whose edge tiles have all stayed put is trusted.
        bool steady = true;
        for (int c = 0; c < kCols; ++c)
          if (r.replace[c] && r.valid[c] && stable_[ri][c] < kSteadyFrames) steady = false;
        if (steady && (row_stored_[ri] || !m.has_replace)) {
          for (int c = 0; c < kCols; ++c) m.replace[c] = r.replace[c];
          m.has_replace = true;
        }
        if (m.has_replace) {
          for (int c = 0; c < kCols; ++c) r.replace[c] = m.replace[c];
        } else if (!steady) {
          for (int c = 0; c < kCols; ++c)
            if (r.valid[c] && stable_[ri][c] < kSteadyFrames) r.replace[c] = false;
        }
      }
    }
    for (int c = 0; c < kCols; ++c) if (under[c]) r.replace[c] = true;
  }

  // Redraw replaced tiles inside the original picture, keeping sprites.
  const uint8_t* frame = ppu.frame();
  const uint8_t* oam = ppu.frame_oam();
  const int marker_h = ppu.tall_sprites() ? 16 : 8;
  auto in_marker = [&](int x, int y) {
    const int top = oam[0] + 1, left = oam[3];
    return y >= top && y < top + marker_h && x >= left && x < left + 8;
  };
  for (int y = 0; y < 240; ++y) {
    const Row& r = rows_[row_of_line_[y]];
    const int line = y - r.y0;
    for (int c = 0; c < kCols; ++c) {
      if (!r.replace[c]) continue;
      int sr, sc;
      const int ph = c % r.period;
      sc = c < kCols / 2 ? r.mode_left[ph] : r.mode_right[ph];
      sr = row_of_line_[y];
      if (sc < 0) continue;
      const Row& s = rows_[sr];
      for (int px = 0; px < 8; ++px) {
        int x = c * 8 - r.fx + px;
        if (x < 0 || x > 255) continue;
        // Keep sprites (the opponent is drawn with sprites and may lean over
        // the posts), except sprite 0: the game parks it at the ring's edge
        // as a timing marker, and it shows as a speck on the mat.
        if (frame[y * 256 + x] != bg_[y * 256 + x] && !in_marker(x, y)) continue;
        canvas[size_t(y) * canvas_w + margin + x] = bg_[(s.y0 + line % s.h) * 256 + sc * 8 - s.fx + px];
      }
    }
  }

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
