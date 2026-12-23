#pragma once
#include <SDL3/SDL.h>

#include <string>

#include "app/models.h"

namespace apo {

// The launcher's shared look: colours, backdrop, logo, text and the model
// behind the menu. Positions are in menu units (`scale` pixels each).
class Look {
 public:
  struct Rgb { Uint8 r, g, b; };
  static constexpr Rgb kGold{250, 192, 0}, kRed{214, 28, 30}, kWhite{245, 243, 236}, kSoft{176, 194, 214},
      kDim{112, 138, 164}, kGood{120, 224, 144}, kBad{255, 150, 128}, kPanel{12, 54, 90};

  explicit Look(SDL_Renderer* ren) : ren_(ren), model_(ren) {}
  ~Look() { if (logo_) SDL_DestroyTexture(logo_); }
  Look(const Look&) = delete;
  Look& operator=(const Look&) = delete;

  // Starts a frame: measures the window and paints the backdrop.
  void begin();
  float scale() const { return scale_; }
  float width() const { return w_; }
  float height() const { return h_; }

  void text(float x, float y, const std::string& t, Rgb c, float k = 1);
  void centered(float cx, float y, const std::string& t, Rgb c, float k = 1);
  // Text size nearest to k that keeps the pixels of the font square.
  float crisp(float k) const;
  // Slanted bar behind the highlighted option.
  void bar(float x, float y, float w, float h);
  void box(float x, float y, float w, float h, Rgb c, bool fill);
  void logo(float cx, float y, float w);
  static constexpr float kLogoShape = 1160.0f / 462.0f;  // width / height
  // The large model behind a page. Draw it first: it's dimmed so that the
  // options stay easy to read on top of it.
  // Nothing of it is above `top`.
  void model(Model m, float top = 25);

 private:
  SDL_Renderer* ren_;
  ModelView model_;
  SDL_Texture* logo_ = nullptr;
  float scale_ = 2, w_ = 640, h_ = 360;
};

}  // namespace apo
