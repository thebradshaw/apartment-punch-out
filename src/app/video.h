#pragma once
#include <cstdint>
#include <vector>

#include "app/settings.h"
#include "app/widescreen.h"
#include "core/ppu.h"

namespace apo {

// Turns the NES picture into the final RGB image: widescreen extension,
// pixel aspect and scanline / CRT filters. Runs on the CPU so it behaves the
// same on every graphics driver.
class VideoComposer {
 public:
  // Width of the NES-pixel canvas before filters (256 when widescreen is off).
  static int canvas_width(const Settings& s);
  // Width of one NES pixel on screen relative to its height.
  static float pixel_aspect(const Settings& s) { return s.aspect == PixelAspect::Tv ? 8.0f / 7.0f : 1.0f; }
  // How many output pixels each NES pixel becomes (filters need room for detail).
  static int scale(const Settings& s) { return s.filter == Filter::None ? 1 : 3; }
  // Visible lines: 224 with overscan cropped, else 240.
  static int lines(const Settings& s) { return s.crop_overscan ? 224 : 240; }

  // Builds the image into rgb (XRGB8888), returns its size.
  void compose(const Ppu& ppu, const Settings& s, int& out_w, int& out_h);
  const std::vector<uint32_t>& pixels() const { return rgb_; }

 private:
  WideExtender extender_;
  std::vector<uint8_t> canvas_;  // NES colour indices, canvas_w x 240
  std::vector<uint32_t> rgb_;
};

}  // namespace apo
