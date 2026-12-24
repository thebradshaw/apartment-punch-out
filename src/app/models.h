#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace apo {

// Small low poly objects for the launcher, one per menu option. They are
// built from boxes, lathed shapes and cut-outs in code, so no model files
// ship, and drawn by a little flat-shaded software renderer.
enum class Model {
  None, Glove, TwoGloves, Globe, Cartridge, GoldCartridge, Gear, Chip, WideTv, PixelHeart, CrtTv,
  Frame, Stopwatch, TornTv, BigTv, OldTv, PunchPad, Bolt, Pad, Bell, Door, VoxelBoxer
};

class ModelView {
 public:
  explicit ModelView(SDL_Renderer* ren) : ren_(ren) {}
  ~ModelView() { if (tex_) SDL_DestroyTexture(tex_); }
  ModelView(const ModelView&) = delete;
  ModelView& operator=(const ModelView&) = delete;

  // Draws the model in a square, in render units (`scale` = pixels per
  // unit). A new model pops in.
  void draw(Model m, float x, float y, float size, float scale);

 private:
  void render(int n, float t, float zoom);

  SDL_Renderer* ren_;
  SDL_Texture* tex_ = nullptr;
  int tex_n_ = 0;
  Model model_ = Model::None;
  Uint64 since_ = 0, drawn_ = 0;
  std::vector<uint32_t> color_, small_;
  std::vector<float> depth_;
};

}  // namespace apo
