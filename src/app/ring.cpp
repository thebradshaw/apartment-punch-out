#include "app/ring.h"

#include <algorithm>
#include <cstdlib>

namespace apo {

namespace {
constexpr int kFirstCol = 54;  // map column at the left of the picture
constexpr int kHome = (kFirstCol * 8) & 511;
constexpr uint8_t kMat = 0xFE, kMatTop = 0xFF, kUnused = 0xFD;

// Map tile at ring column v (0-31 is the NES picture).
uint8_t ring_tile(const Ppu& p, int v, int row) { return p.tile_at((kFirstCol + v) & 63, row); }

// How far this line is scrolled from the ring's resting position.
int shift_of(const Ppu& p, int y) { return ((p.line_scroll_x(y) - kHome + 256) & 511) - 256; }

bool is_mat(uint8_t t) { return t == kMat || t == kMatTop || t == kUnused; }

// Background pixel at picture position x, which may lie beyond the edges.
uint8_t wide_pixel(const Ppu& p, int y, int x) {
  x = std::clamp(x, -Ppu::kSide, 255 + Ppu::kSide);
  if (x < 0 || (x < 8 && p.left_clipped(y))) return p.side_left(y)[Ppu::kSide + x];
  if (x > 255) return p.side_right(y)[x - 256];
  return p.background()[y * 256 + x];
}
}  // namespace

bool RingView::on_screen(const Ppu& p) {
  // The two ring posts, always these tiles.
  if (ring_tile(p, 0, 7) != 0x78 || ring_tile(p, 1, 7) != 0x79 || ring_tile(p, 0, 9) != 0x7D ||
      ring_tile(p, 30, 7) != 0xD0 || ring_tile(p, 31, 7) != 0xD1 || ring_tile(p, 31, 9) != 0xDE)
    return false;
  for (int y : {20, 60, 180})
    if (std::abs(shift_of(p, y)) > 32) return false;
  return true;
}

void RingView::track_referee(const Ppu& p, int margin) {
  // A repeated or skipped frame (pause, loaded state) starts afresh.
  if (p.frame_count() != last_frame_ + 1) { hist_n_ = 0; exit_t_ = -1; enter_from_ = 0; }
  last_frame_ = p.frame_count();

  const bool was = ref_.present;
  ref_.present = false;
  int lo = 99, hi = -1;
  // Mac stays left of column 18, so anything right of that is the referee.
  for (int row = kRefTop / 8; row < (kRefTop + kRefH) / 8; ++row)
    for (int v = 18; v < 44; ++v)
      if (!is_mat(ring_tile(p, v, row))) { lo = std::min(lo, v); hi = std::max(hi, v); }
  if (hi >= 0) {
    ref_.present = true;
    ref_.w = std::min((hi - lo + 1) * 8, kRefW);
    ref_.x = lo * 8;
    for (auto& r : ref_.px) std::fill(std::begin(r), std::end(r), uint8_t(0xFF));
    for (int y = 0; y < 240; ++y) {
      const int my = p.line_scroll_y(y);
      if (my < kRefTop || my >= kRefTop + kRefH) continue;
      const int s = shift_of(p, y);
      for (int i = 0; i < ref_.w; ++i)
        if (!is_mat(ring_tile(p, lo + i / 8, my / 8)))
          ref_.px[my - kRefTop][i] = wide_pixel(p, y, ref_.x + i - s);
    }
  }

  if (ref_.present) {
    exit_t_ = -1;
    if (!was) {
      hist_n_ = 0;
      // Appearing at the edge of the NES picture: start him at the edge of
      // the wide one and let him catch up over his walk in.
      enter_from_ = ref_.x >= 28 * 8 ? std::max(0, 256 + margin - ref_.x) : 0;
    } else if (enter_from_ > 0) {
      enter_from_ = std::max(0, enter_from_ - 2);
    }
    hist_[hist_n_++ % kCycle] = ref_;
  } else {
    // Deleted at the edge: carry on walking with his last two steps.
    if (was && hist_n_ >= kCycle && hist_[(hist_n_ - 1) % kCycle].x >= 28 * 8) exit_t_ = 0;
    else if (exit_t_ >= 0) ++exit_t_;
  }
}

void RingView::blit_referee(const RefFrame& r, int dx, uint8_t* layer, int margin) const {
  const int w = 256 + 2 * margin;
  for (int y = 0; y < kRefH; ++y)
    for (int i = 0; i < r.w; ++i) {
      const int x = margin + r.x + i + dx;
      if (r.px[y][i] != 0xFF && x >= 0 && x < w) layer[size_t(kRefTop + y) * w + x] = r.px[y][i];
    }
}

bool RingView::draw(const Ppu& p, uint8_t* canvas, int canvas_w) {
  const int margin = (canvas_w - 256) / 2;
  if (margin > Ppu::kSide || !on_screen(p)) {
    ref_.present = false;
    exit_t_ = -1;
    return false;
  }
  track_referee(p, margin);

  layer_.resize(size_t(canvas_w) * 240);
  for (int y = 0; y < 240; ++y) {
    uint8_t* out = layer_.data() + size_t(y) * canvas_w;
    const int s = shift_of(p, y), row = p.line_scroll_y(y) / 8;
    // Plain mat colour on this line, from any empty tile on screen.
    int mat = -1;
    if (row >= 10)
      for (int v = 4; v < 28 && mat < 0; ++v)
        if (is_mat(ring_tile(p, v, row))) mat = wide_pixel(p, y, v * 8 - s);
    mat_[y] = mat;
    for (int i = 0; i < canvas_w; ++i) {
      const int rx = i - margin + s;  // pixel position in the ring
      const int v = rx >= 0 ? rx / 8 : -((7 - rx) / 8);
      int src = rx;
      if (row < 6) {
        // Wall: the end tiles are plain wall for their row.
        if (v < 0) src = rx & 7;
        else if (v > 31) src = 31 * 8 + (rx & 7);
      } else if (row < 10) {
        // Crowd: repeats every 8 tiles between the posts.
        while (src < 4 * 8) src += 64;
        while (src >= 29 * 8) src -= 64;
      } else if (mat >= 0) {
        const bool post = row < 12 && (v < 3 || v > 28);
        const bool referee = ref_.present && v >= 18 && row >= kRefTop / 8 && row < (kRefTop + kRefH) / 8;
        if (v < 0 || v > 31 || post || referee) { out[i] = uint8_t(mat); continue; }
      }
      out[i] = wide_pixel(p, y, src - s);
    }
  }

  if (ref_.present) {
    blit_referee(ref_, enter_from_, layer_.data(), margin);
  } else if (exit_t_ >= 0) {
    const int d = 16 * (1 + exit_t_ / kCycle);
    const RefFrame& r = hist_[(hist_n_ + exit_t_ % kCycle) % kCycle];
    if (r.x + d >= 256 + margin) exit_t_ = -1;
    else blit_referee(r, d, layer_.data(), margin);
  }

  // Sprites on top, except sprite 0, which only times the screen split.
  const uint8_t* frame = p.frame();
  const uint8_t* owner = p.sprite_owner();
  for (int y = 0; y < 240; ++y) {
    uint8_t* out = canvas + size_t(y) * canvas_w;
    std::copy_n(layer_.data() + size_t(y) * canvas_w, canvas_w, out);
    for (int x = 0; x < 256; ++x)
      if (owner[y * 256 + x] > 1) out[margin + x] = frame[y * 256 + x];
    const uint8_t* over = p.sprite_overhang(y);
    for (int k = 0; k < 8 && k < margin; ++k)
      if (over[k] != 0xFF) out[margin + 256 + k] = over[k];
  }
  return true;
}

}  // namespace apo
