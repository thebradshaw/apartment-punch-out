#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

#include "app/settings.h"
#include "app/voxel.h"
#include "app/widescreen.h"
#include "core/ppu.h"

namespace apo {

// The 3D view: the game's own picture taken apart and rebuilt as a scene.
//
// In a fight the opponent (sprites) and the referee and Mac (tiles on the
// mat) become voxel figures standing in a ring with real ropes and posts,
// in front of the crowd and the wall with the score boxes. Each one is
// placed so that from the straight-on view it covers the same part of the
// screen as in the 2D picture; only the space between them is new. Nothing
// is read from the game beyond its picture, so play is exactly the same.
//
// Every other screen is a relief: lettering and pictures stand out from the
// backdrop, with sprites on top.
class Scene3D {
 public:
  Scene3D();
  ~Scene3D() { release(); }

  // Takes the latest game picture. Call once per shown game frame.
  void update(const Ppu& ppu, const Settings& s);
  // Draws to the whole output, moving the camera by the time since last call.
  void draw(SDL_Renderer* ren, const Settings& s, int out_w, int out_h);
  // Frees textures; needed before the renderer goes away.
  void release();

  // Camera controls. Steering is in turns per second style units, -1 to 1.
  void steer(float x, float y, float zoom) { steer_x_ = x; steer_y_ = y; steer_zoom_ = zoom; }
  void orbit(float yaw, float pitch) { yaw_ += yaw; pitch_ += pitch; limit(); }
  void zoom(float factor) { zoom_ *= factor; limit(); }
  const char* next_view(int dir);  // ready-made angles; returns the name
  void reset_view();
  // Slow drift that shows the depth while nothing moves. Off for tests.
  void set_drift(bool on) { drift_ = on; }

  int quads() const { return batch_.quads(); }
  bool in_ring() const { return ring_; }

 private:
  struct Figure {
    VoxelFigure body;
    int x0 = 0, y0 = 0;      // picture position of its top left pixel
    float foot_x = 0;        // picture column it stands on
    int foot_y = 0;          // picture row of its lowest solid pixels
    float ground_y = 0;      // picture row of the floor beneath it
    bool sprite = false, flat = false;
  };
  // Where a figure last touched the floor, so a hop goes up, not backwards.
  struct Track { float x, ground; bool sprite, seen; };

  void update_ring(const Ppu& ppu, const RingView& ring);
  void update_relief(const Ppu& ppu, int hidden);  // hidden: overscan lines
  void find_figures(const std::vector<uint8_t>& px, bool sprite);
  void settle_figures();
  void draw_ring(const Camera& base, const Camera& cam);
  void draw_relief();
  void draw_strip(const Camera& base, SDL_Texture* tex, float z, int y0, int y1, float light, SDL_FPoint move = {0, 0});
  void upload(SDL_Renderer* ren);
  void draw_filter(SDL_Renderer* ren, const Settings& s, int out_w, int out_h);
  void limit();

  WideExtender extender_;
  std::vector<uint8_t> canvas_;  // colour indices, cw_ x 240
  int cw_ = 0, margin_ = 0;
  bool ring_ = false, dirty_ = false;

  // Fight.
  std::vector<Figure> figures_, last_figures_;
  std::vector<Track> tracks_;
  uint8_t mat_color_ = 0;
  struct Rope { int y; uint8_t color[2]; };
  std::vector<Rope> ropes_;
  uint8_t post_[32] = {};        // colour of each row of a ring post
  static constexpr int kStripW = 768, kStripTop = 48, kStripH = 128;

  // Picture layers as textures: [0] the backdrop, [1] what stands out from
  // it, [2] sprites (or, in a fight, the crowd's faces).
  std::vector<uint32_t> layer_px_[3];
  SDL_Texture* layer_tex_[3] = {};
  // For reliefs, how each 16x16 cell of a layer is filled, so that covered
  // and empty parts cost the graphics card nothing.
  enum Cover : uint8_t { kEmpty, kPartly, kFull };
  static constexpr int kCell = 16;
  std::vector<uint8_t> cover_[3];
  int layer_w_ = 0, layer_h_ = 0, tex_w_ = 0, tex_h_ = 0;
  uint32_t edge_color_ = 0;

  SDL_Texture* target_ = nullptr;
  int target_w_ = 0, target_h_ = 0;
  SDL_Texture* filter_tex_ = nullptr;
  int filter_kind_ = -1;
  // Smoothing is given up step by step when the computer can't keep the
  // game at full speed.
  float smooth_ = 2.0f;
  int slow_frames_ = 0;

  float yaw_ = 0, pitch_ = 0, zoom_ = 1;               // chosen
  float yaw_now_ = 0, pitch_now_ = 0, zoom_now_ = 1;   // eased towards it
  float steer_x_ = 0, steer_y_ = 0, steer_zoom_ = 0;
  int view_ = 0;
  float clock_ = 0;
  Uint64 last_ns_ = 0;
  bool drift_ = true;
  QuadBatch batch_;
};

}  // namespace apo
