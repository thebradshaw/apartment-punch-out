#include "app/video.h"

#include <cmath>

#include "core/palette.h"

namespace apo {

int VideoComposer::canvas_width(const Settings& s) {
  if (s.widescreen == Wide::Off) return 256;
  if (s.widescreen == Wide::W16x10) {
    // Just wide enough to fill 16:10 (whole tiles would leave black bars
    // above and below on a Steam Deck).
    const float w = float(lines(s)) * 16.0f / 10.0f / pixel_aspect(s);
    return 256 + int(std::ceil((w - 256.0f) / 2.0f)) * 2;
  }
  // Wide enough to fill 16:9 at the visible height, rounded up to whole tiles per side.
  float w = float(lines(s)) * 16.0f / 9.0f / pixel_aspect(s);
  int margin = int(std::ceil((w - 256.0f) / 2.0f / 8.0f)) * 8;
  return 256 + margin * 2;
}

void VideoComposer::compose(const Ppu& ppu, const Settings& s, int& out_w, int& out_h) {
  const int cw = canvas_width(s);
  const int margin = (cw - 256) / 2;
  canvas_.resize(size_t(cw) * 240);
  const uint8_t* frame = ppu.frame();

  for (int y = 0; y < 240; ++y) {
    uint8_t* row = canvas_.data() + size_t(y) * cw;
    const uint8_t* src = frame + y * 256;
    for (int x = 0; x < 256; ++x) row[margin + x] = src[x];
  }
  if (margin) extender_.extend(ppu, canvas_.data(), cw);

  const int k = scale(s);
  const int top = s.crop_overscan ? 8 : 0;
  const int vis = lines(s);
  out_w = cw * k;
  out_h = vis * k;
  rgb_.resize(size_t(out_w) * out_h);

  if (k == 1) {
    const uint8_t* src = canvas_.data() + size_t(top) * cw;
    for (size_t i = 0; i < size_t(cw) * vis; ++i) rgb_[i] = kNesPalette[src[i] & 63];
    return;
  }

  // 3x3 cells. Scanlines darken the third row of each line. CRT adds an RGB
  // aperture mask and a little horizontal glow.
  const bool crt = s.filter == Filter::Crt;
  static constexpr float kRow[3] = {1.0f, 0.92f, 0.45f};
  for (int y = 0; y < vis; ++y) {
    const uint8_t* row = canvas_.data() + size_t(y + top) * cw;
    for (int x = 0; x < cw; ++x) {
      uint32_t c = kNesPalette[row[x] & 63];
      float r = float(c >> 16 & 255), g = float(c >> 8 & 255), b = float(c & 255);
      if (crt) {
        uint32_t l = kNesPalette[row[x > 0 ? x - 1 : x] & 63];
        uint32_t rr = kNesPalette[row[x + 1 < cw ? x + 1 : x] & 63];
        r = r * 0.8f + (float(l >> 16 & 255) + float(rr >> 16 & 255)) * 0.1f;
        g = g * 0.8f + (float(l >> 8 & 255) + float(rr >> 8 & 255)) * 0.1f;
        b = b * 0.8f + (float(l & 255) + float(rr & 255)) * 0.1f;
      }
      for (int sy = 0; sy < 3; ++sy) {
        uint32_t* out = rgb_.data() + size_t(y * 3 + sy) * out_w + x * 3;
        float f = kRow[sy];
        for (int sx = 0; sx < 3; ++sx) {
          float mr = 1, mg = 1, mb = 1;
          if (crt) {
            // Each sub-column favours one phosphor colour; boost to keep brightness.
            mr = sx == 0 ? 1.25f : 0.8f;
            mg = sx == 1 ? 1.25f : 0.8f;
            mb = sx == 2 ? 1.25f : 0.8f;
          }
          auto clamp = [](float v) { return uint32_t(v > 255 ? 255 : v < 0 ? 0 : v); };
          out[sx] = (clamp(r * f * mr) << 16) | (clamp(g * f * mg) << 8) | clamp(b * f * mb);
        }
      }
    }
  }
}

}  // namespace apo
