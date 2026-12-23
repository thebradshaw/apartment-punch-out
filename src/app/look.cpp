#include "app/look.h"

#include <algorithm>
#include <cmath>

#include "app/logo_data.h"

namespace apo {

namespace {
SDL_Vertex vert(float x, float y, Look::Rgb c, float a = 1) {
  return {{x, y}, {float(c.r) / 255, float(c.g) / 255, float(c.b) / 255, a}, {0, 0}};
}
}  // namespace

void Look::begin() {
  int pw, ph;
  SDL_GetRenderOutputSize(ren_, &pw, &ph);
  scale_ = ph >= 1000 ? std::floor(float(ph) / 350) : 2.0f;
  // Small or narrow windows shrink the page, so nothing is cut off.
  scale_ = std::max(0.5f, std::min({scale_, float(pw) / 640, float(ph) / 360}));
  w_ = float(pw) / scale_;
  h_ = float(ph) / scale_;
  SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  SDL_SetRenderScale(ren_, scale_, scale_);
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  const Rgb top{6, 46, 82}, low{2, 20, 40};
  const SDL_Vertex v[4] = {vert(0, 0, top), vert(w_, 0, top), vert(w_, h_, low), vert(0, h_, low)};
  const int quad[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(ren_, nullptr, v, 4, quad, 6);
  // Three ring ropes along the bottom, behind the key hints.
  const Rgb ropes[3] = {kWhite, kRed, kWhite};
  for (int i = 0; i < 3; ++i) {
    SDL_SetRenderDrawColor(ren_, ropes[i].r, ropes[i].g, ropes[i].b, 60);
    const SDL_FRect r{0, h_ - 34 + float(i) * 12, w_, 2};
    SDL_RenderFillRect(ren_, &r);
  }
}

float Look::crisp(float k) const { return std::max(1.0f, std::round(k * scale_)) / scale_; }

void Look::text(float x, float y, const std::string& t, Rgb c, float k) {
  SDL_SetRenderScale(ren_, scale_ * k, scale_ * k);
  // A thin dark outline keeps text clear of the model behind it.
  SDL_SetRenderDrawColor(ren_, 0, 10, 22, 255);
  const float o = 0.5f / k;
  for (int i = 0; i < 9; ++i) {
    if (i != 4) SDL_RenderDebugText(ren_, x / k + float(i % 3 - 1) * o, y / k + float(i / 3 - 1) * o, t.c_str());
  }
  SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255);
  SDL_RenderDebugText(ren_, x / k, y / k, t.c_str());
  SDL_SetRenderScale(ren_, scale_, scale_);
}

void Look::centered(float cx, float y, const std::string& t, Rgb c, float k) {
  text(cx - float(t.size()) * 4 * k, y, t, c, k);
}

void Look::bar(float x, float y, float w, float h) {
  const float lean = h * 0.35f;
  const int quad[6] = {0, 1, 2, 0, 2, 3};
  auto slab = [&](float dx, float dy, Rgb c) {
    const SDL_Vertex v[4] = {vert(x + lean + dx, y + dy, c), vert(x + w + lean + dx, y + dy, c),
                             vert(x + w + dx, y + h + dy, c), vert(x + dx, y + h + dy, c)};
    SDL_RenderGeometry(ren_, nullptr, v, 4, quad, 6);
  };
  slab(2, 2, {90, 8, 14});
  slab(0, 0, kRed);
}

void Look::box(float x, float y, float w, float h, Rgb c, bool fill) {
  SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255);
  const SDL_FRect r{x, y, w, h};
  if (fill) SDL_RenderFillRect(ren_, &r);
  else SDL_RenderRect(ren_, &r);
}

void Look::logo(float cx, float y, float w) {
  if (!logo_) {
    if (SDL_Surface* s = SDL_LoadPNG_IO(SDL_IOFromConstMem(kLogoPng, sizeof kLogoPng), true)) {
      logo_ = SDL_CreateTextureFromSurface(ren_, s);
      SDL_DestroySurface(s);
    }
    if (!logo_) return;
    SDL_SetTextureScaleMode(logo_, SDL_SCALEMODE_LINEAR);
  }
  const SDL_FRect r{cx - w / 2, y, w, w / kLogoShape};
  SDL_RenderTexture(ren_, logo_, nullptr, &r);
}

void Look::model(Model m, float top) {
  const float size = std::min(h_ - 25 - top, w_ * 0.8f), cx = w_ / 2, y = top + (h_ - 25 - top - size) / 2;
  // A pool of light on the canvas under it.
  constexpr int kEdge = 28;
  SDL_Vertex v[kEdge + 1];
  int idx[kEdge * 3];
  const Rgb glow{90, 160, 230};
  v[0] = vert(cx, y + size * 0.9f, glow, 0.45f);
  for (int i = 0; i < kEdge; ++i) {
    const float a = 6.2831853f * float(i) / kEdge;
    v[i + 1] = vert(cx + std::cos(a) * size * 0.6f, y + size * 0.9f + std::sin(a) * size * 0.13f, glow, 0);
    idx[i * 3] = 0;
    idx[i * 3 + 1] = i + 1;
    idx[i * 3 + 2] = (i + 1) % kEdge + 1;
  }
  SDL_RenderGeometry(ren_, nullptr, v, kEdge + 1, idx, kEdge * 3);
  model_.draw(m, cx - size / 2, y, size, scale_);
}

}  // namespace apo
