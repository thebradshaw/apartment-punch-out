#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace apo {

struct Vec3 { float x = 0, y = 0, z = 0; };

// Where the 3D view is seen from: a pivot looked at from `dist` away.
// x is right, y is up, z comes out of the screen.
struct Camera {
  Vec3 pivot;
  float yaw = 0, pitch = 0;  // radians
  float dist = 380;
  float focal = 380;         // output pixels per unit at distance 1
  float cx = 0, cy = 0;      // output position of the pivot
  float aspect = 1;          // pixel width relative to height

  void prepare();
  Vec3 eye() const { return eye_; }
  // Output position. Points at or behind the eye are held just in front.
  SDL_FPoint project(const Vec3& p) const;
  // The point on the plane z = z0, or on the floor y = 0, seen at an output
  // position. The camera must not be looking along the plane.
  Vec3 on_plane(float sx, float sy, float z0) const;
  Vec3 on_floor(float sx, float sy) const;

 private:
  Vec3 ray(float sx, float sy) const;
  float sy_ = 0, cy_ = 1, sp_ = 0, cp_ = 1;
  Vec3 eye_;
};

// Collects quads and draws them in order: SDL's renderer has no depth
// buffer, so everything is added from back to front.
class QuadBatch {
 public:
  void begin(SDL_Renderer* ren, const Camera& cam) { ren_ = ren; cam_ = &cam; quads_ = 0; }
  // Corners go around the quad.
  void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, SDL_FColor col);
  // Made larger on screen by `grow` pixels in every direction.
  void quad_grown(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float grow, SDL_FColor col);
  // The same as quad() with a colour for each corner.
  void quad_shaded(const Vec3 p[4], const SDL_FColor col[4]);
  void quad_tex(const Vec3 p[4], const SDL_FPoint uv[4], SDL_FColor col, SDL_Texture* tex);
  void box(const Vec3& lo, const Vec3& hi, SDL_FColor col);
  void flush();
  int quads() const { return quads_; }

 private:
  void push(const SDL_FPoint p[4], SDL_FColor col, const SDL_FPoint* uv);
  SDL_Renderer* ren_ = nullptr;
  const Camera* cam_ = nullptr;
  SDL_Texture* tex_ = nullptr;
  std::vector<SDL_Vertex> verts_;
  std::vector<int> index_;
  int quads_ = 0;
};

SDL_FColor nes_color(uint8_t index, float light = 1.0f, float alpha = 1.0f);

// A flat drawing given a rounded body. Each pixel becomes a bar whose length
// adds up the roundness of the whole body, the roundness of its own part (a
// patch of colour between drawn lines: a glove, a cheek, a muscle) and a step
// forward for parts that lie in front of the body. Coloured like a cel: flat
// bands of light, and a black line around the edge as seen from the camera.
class VoxelFigure {
 public:
  static constexpr uint8_t kNone = 0xFF;
  // px is w x h colour indices, kNone where there is nothing.
  void build(const std::vector<uint8_t>& px, int w, int h);
  // Stands the figure so that pixel column `foot_x`, row `foot_y` touches
  // `foot`, each pixel `sx` wide and `sy` tall, `sz` deep.
  void draw(QuadBatch& out, const Camera& cam, const Vec3& foot, float foot_x, float foot_y, float sx,
            float sy, float sz) const;
  // The figure's outline laid on the floor (y = 0), away from the light.
  void draw_shadow(QuadBatch& out, const Vec3& foot, float foot_x, float foot_y, float sx, float sy,
                   SDL_FColor col) const;
  bool same_as(const std::vector<uint8_t>& px, int w, int h) const { return w == w_ && h == h_ && px == source_; }
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  enum Band : uint8_t { kShade, kPlain, kBright };
  static constexpr float kLine = 0.9f;  // width of the outline, in NES pixels
  struct Cell {
    uint8_t color = kNone;
    Band light = kPlain;
    bool cloth = false;  // black clothes or hair, not a drawn line
    int8_t front = 0, back = 0;
  };
  const Cell& at(int x, int y) const { return cells_[size_t(y + 1) * (w_ + 2) + x + 1]; }
  void clean_bands();
  static SDL_FColor lit(const Cell& c, Band band);
  int w_ = 0, h_ = 0;
  std::vector<uint8_t> source_;
  std::vector<Cell> cells_;  // with an empty border of one
};

}  // namespace apo
