#include "app/voxel.h"

#include <algorithm>
#include <cmath>

#include "core/palette.h"

namespace apo {

void Camera::prepare() {
  sy_ = std::sin(yaw); cy_ = std::cos(yaw);
  sp_ = std::sin(pitch); cp_ = std::cos(pitch);
  eye_ = {pivot.x + dist * sy_ * cp_, pivot.y + dist * sp_, pivot.z + dist * cy_ * cp_};
}

SDL_FPoint Camera::project(const Vec3& p) const {
  const float x = p.x - pivot.x, y = p.y - pivot.y, z = p.z - pivot.z;
  const float rx = x * cy_ - z * sy_;      // right
  const float fz = x * sy_ + z * cy_;      // towards the eye, level
  const float ry = y * cp_ - fz * sp_;     // up
  const float d = std::max(1.0f, dist - (fz * cp_ + y * sp_));
  const float k = focal / d;
  return {cx + rx * k * aspect, cy - ry * k};
}

Vec3 Camera::ray(float sx, float sy) const {
  const float rx = (sx - cx) / (focal * aspect), ry = (cy - sy) / focal;
  // Right, up and forward directions of the view.
  return {rx * cy_ - ry * sy_ * sp_ - sy_ * cp_, ry * cp_ - sp_, -rx * sy_ - ry * cy_ * sp_ - cy_ * cp_};
}

Vec3 Camera::on_plane(float sx, float sy, float z0) const {
  const Vec3 r = ray(sx, sy);
  const float t = (z0 - eye_.z) / r.z;
  return {eye_.x + r.x * t, eye_.y + r.y * t, z0};
}

Vec3 Camera::on_floor(float sx, float sy) const {
  const Vec3 r = ray(sx, sy);
  const float t = -eye_.y / r.y;
  return {eye_.x + r.x * t, 0, eye_.z + r.z * t};
}

SDL_FColor nes_color(uint8_t index, float light, float alpha) {
  const uint32_t c = kNesPalette[index & 63];
  auto f = [&](int shift) { return std::min(1.0f, float(c >> shift & 255) / 255.0f * light); };
  return {f(16), f(8), f(0), alpha};
}

void QuadBatch::push(const SDL_FPoint p[4], SDL_FColor col, const SDL_FPoint* uv) {
  const int base = int(verts_.size());
  for (int i = 0; i < 4; ++i) verts_.push_back({p[i], col, uv ? uv[i] : SDL_FPoint{0, 0}});
  for (int i : {0, 1, 2, 0, 2, 3}) index_.push_back(base + i);
  ++quads_;
  if (verts_.size() >= 32768) flush();
}

void QuadBatch::quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, SDL_FColor col) {
  if (tex_) { flush(); tex_ = nullptr; }
  const SDL_FPoint p[4] = {cam_->project(a), cam_->project(b), cam_->project(c), cam_->project(d)};
  push(p, col, nullptr);
}

void QuadBatch::quad_shaded(const Vec3 p[4], const SDL_FColor col[4]) {
  quad(p[0], p[1], p[2], p[3], col[0]);
  if (verts_.empty()) return;  // just drawn: a full batch
  for (int i = 1; i < 4; ++i) verts_[verts_.size() - 4 + i].color = col[i];
}

void QuadBatch::quad_tex(const Vec3 p[4], const SDL_FPoint uv[4], SDL_FColor col, SDL_Texture* tex) {
  if (tex_ != tex) { flush(); tex_ = tex; }
  const SDL_FPoint q[4] = {cam_->project(p[0]), cam_->project(p[1]), cam_->project(p[2]), cam_->project(p[3])};
  push(q, col, uv);
}

void QuadBatch::box(const Vec3& lo, const Vec3& hi, SDL_FColor col) {
  const Vec3 e = cam_->eye();
  auto lit = [&](float k) { return SDL_FColor{std::min(1.0f, col.r * k), std::min(1.0f, col.g * k), std::min(1.0f, col.b * k), col.a}; };
  if (e.x < lo.x) quad({lo.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {lo.x, hi.y, hi.z}, {lo.x, lo.y, hi.z}, lit(0.8f));
  if (e.x > hi.x) quad({hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {hi.x, lo.y, hi.z}, lit(0.62f));
  if (e.y > hi.y) quad({lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, lit(1.1f));
  if (e.y < lo.y) quad({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z}, lit(0.5f));
  if (e.z > hi.z) quad({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, col);
}

void QuadBatch::flush() {
  if (!verts_.empty())
    SDL_RenderGeometry(ren_, tex_, verts_.data(), int(verts_.size()), index_.data(), int(index_.size()));
  verts_.clear();
  index_.clear();
}

namespace {
// Distance of every cell to the nearest zero cell, in thirds of a pixel.
void distance_field(std::vector<int>& d, int w, int h) {
  auto pass = [&](int x, int y, int dx, int dy, int cost) {
    int& v = d[size_t(y) * w + x];
    v = std::min(v, d[size_t(y + dy) * w + x + dx] + cost);
  };
  for (int y = 1; y < h - 1; ++y)
    for (int x = 1; x < w - 1; ++x) { pass(x, y, -1, 0, 3); pass(x, y, 0, -1, 3); pass(x, y, -1, -1, 4); pass(x, y, 1, -1, 4); }
  for (int y = h - 2; y > 0; --y)
    for (int x = w - 2; x > 0; --x) { pass(x, y, 1, 0, 3); pass(x, y, 0, 1, 3); pass(x, y, 1, 1, 4); pass(x, y, -1, 1, 4); }
}

// A quarter circle: 0 at the edge, 1 from `reach` thirds inwards.
float dome(int d, float reach) {
  const float t = 1.0f - std::min(1.0f, float(d) / reach);
  return std::sqrt(1.0f - t * t);
}
}  // namespace

void VoxelFigure::build(const std::vector<uint8_t>& px, int w, int h) {
  w_ = w;
  h_ = h;
  const int W = w + 2, H = h + 2;
  const size_t n = size_t(W) * H;
  cells_.assign(n, Cell{});
  std::vector<uint8_t> dark(n), broad(n);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t c = px[size_t(y) * w + x];
      const size_t i = size_t(y + 1) * W + x + 1;
      cells_[i].color = c;
      if (c == kNone) continue;
      const uint32_t rgb = kNesPalette[c & 63];
      dark[i] = (rgb >> 16 & 255) * 3 + (rgb >> 8 & 255) * 6 + (rgb & 255) < 700;
    }
  // Dark areas at least 3 pixels across are clothes or hair. The rest are
  // drawn lines, which become creases.
  for (int y = 1; y < H - 1; ++y)
    for (int x = 1; x < W - 1; ++x) {
      bool all = true;
      for (int k = 0; k < 9 && all; ++k) all = dark[size_t(y + k / 3 - 1) * W + x + k % 3 - 1];
      if (all) for (int k = 0; k < 9; ++k) broad[size_t(y + k / 3 - 1) * W + x + k % 3 - 1] = 1;
    }
  std::vector<int> outer(n), inner(n);
  for (size_t i = 0; i < n; ++i) {
    const bool solid = cells_[i].color != kNone;
    outer[i] = solid ? 9999 : 0;
    inner[i] = solid && !(dark[i] && !broad[i]) ? 9999 : 0;
  }
  distance_field(outer, W, H);
  distance_field(inner, W, H);

  std::vector<float> raw(n), soft(n);
  for (size_t i = 0; i < n; ++i)
    if (outer[i]) raw[i] = 1.0f + 7.0f * dome(outer[i], 36) + 5.0f * dome(inner[i], 18);
  for (int y = 1; y < H - 1; ++y)
    for (int x = 1; x < W - 1; ++x) {
      const size_t i = size_t(y) * W + x;
      if (!outer[i]) continue;
      float sum = 0, weight = 0;
      for (int k = 0; k < 9; ++k) {
        const size_t j = size_t(y + k / 3 - 1) * W + x + k % 3 - 1;
        if (!outer[j]) continue;
        const float q = k == 4 ? 2.0f : 1.0f;
        sum += raw[j] * q;
        weight += q;
      }
      soft[i] = sum / weight;
    }
  for (int y = 1; y < H - 1; ++y)
    for (int x = 1; x < W - 1; ++x) {
      const size_t i = size_t(y) * W + x;
      Cell& c = cells_[i];
      if (!outer[i]) continue;
      c.front = int8_t(std::lround(soft[i]));
      c.back = int8_t(-std::lround(0.6f * soft[i]));
      // The outline is only a line on the front: behind it the body goes on
      // in the colour just inside.
      c.side = c.color;
      if (dark[i] && !broad[i]) {
        int best = outer[i];
        for (int dy = -3; dy <= 3; ++dy)
          for (int dx = -3; dx <= 3; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 1 || ny < 1 || nx >= W - 1 || ny >= H - 1) continue;
            const size_t j = size_t(ny) * W + nx;
            if (outer[j] && !(dark[j] && !broad[j]) && outer[j] > best) { best = outer[j]; c.side = cells_[j].color; }
          }
      }
      // Light from the upper left, soft enough to keep the game's colours.
      auto slope = [&](size_t a, size_t b) {
        return std::clamp((outer[a] ? soft[a] : soft[i] - 1.5f) - (outer[b] ? soft[b] : soft[i] - 1.5f), -3.0f, 3.0f) * 0.35f;
      };
      const float nx = slope(i - 1, i + 1), ny = slope(i + W, i - W);
      const float len = std::sqrt(nx * nx + ny * ny + 1);
      const float lambert = std::max(0.0f, (-0.40f * nx + 0.52f * ny + 0.755f) / len);
      c.light = uint8_t(std::lround(16 * std::min(1.2f, 0.45f + 0.73f * lambert)));
    }
}

void VoxelFigure::draw(QuadBatch& out, const Camera& cam, const Vec3& foot, float foot_x, float foot_y,
                       float sx, float sy, float sz) const {
  const Vec3 eye = cam.eye();
  // The eye's position in the figure's own pixels. Bars further from it to
  // the side can never cover nearer ones, which gives an exact order.
  const float ex = (eye.x - foot.x) / sx + foot_x, ey = foot_y - (eye.y - foot.y) / sy;
  const float ez = (eye.z - foot.z) / sz;
  const int split_x = std::clamp(int(std::floor(ex)), -1, w_), split_y = std::clamp(int(std::floor(ey)), -1, h_);
  auto X = [&](int x) { return foot.x + (float(x) - foot_x) * sx; };
  auto Y = [&](int y) { return foot.y + (foot_y - float(y)) * sy; };
  auto Z = [&](int z) { return foot.z + float(z) * sz; };

  auto cell = [&](int x, int y) {
    const Cell& c = at(x, y);
    if (c.color == kNone) return;
    const float x0 = X(x), x1 = X(x + 1), y0 = Y(y), y1 = Y(y + 1), front = Z(c.front);
    // The part of a side not hidden by its neighbour.
    auto wall = [&](const Cell& n, float light, auto&& emit) {
      if (n.color == kNone) emit(Z(c.back), nes_color(c.side, light));
      else if (n.front < c.front) emit(Z(n.front), nes_color(c.color, light));
    };
    if (ex < float(x)) wall(at(x - 1, y), 0.84f, [&](float b, SDL_FColor k) { out.quad({x0, y0, b}, {x0, y1, b}, {x0, y1, front}, {x0, y0, front}, k); });
    if (ex > float(x + 1)) wall(at(x + 1, y), 0.62f, [&](float b, SDL_FColor k) { out.quad({x1, y0, b}, {x1, y1, b}, {x1, y1, front}, {x1, y0, front}, k); });
    if (ey < float(y)) wall(at(x, y - 1), 1.08f, [&](float b, SDL_FColor k) { out.quad({x0, y0, b}, {x1, y0, b}, {x1, y0, front}, {x0, y0, front}, k); });
    if (ey > float(y + 1)) wall(at(x, y + 1), 0.5f, [&](float b, SDL_FColor k) { out.quad({x0, y1, b}, {x1, y1, b}, {x1, y1, front}, {x0, y1, front}, k); });
  };
  auto face = [&](int a, int b, int y) {  // columns a to b, all alike
    const Cell& c = at(a, y);
    const float z = Z(c.front);
    out.quad({X(a), Y(y), z}, {X(b + 1), Y(y), z}, {X(b + 1), Y(y + 1), z}, {X(a), Y(y + 1), z},
             nes_color(c.color, float(c.light) / 16.0f));
  };
  auto same = [&](int a, int b, int y) {
    const Cell &p = at(a, y), &q = at(b, y);
    return p.color == q.color && p.front == q.front && p.light == q.light;
  };
  if (ez <= 0) return;  // seen from behind: never happens in this view
  auto row = [&](int y) {
    for (int x = 0; x <= std::min(split_x, w_ - 1);) {
      int e = x;
      while (e + 1 <= std::min(split_x, w_ - 1) && same(x, e + 1, y)) ++e;
      for (int i = x; i <= e; ++i) cell(i, y);
      if (at(x, y).color != kNone) face(x, e, y);
      x = e + 1;
    }
    for (int x = w_ - 1; x > split_x;) {
      int e = x;
      while (e - 1 > split_x && same(x, e - 1, y)) --e;
      for (int i = x; i >= e; --i) cell(i, y);
      if (at(x, y).color != kNone) face(e, x, y);
      x = e - 1;
    }
  };
  for (int y = 0; y <= std::min(split_y, h_ - 1); ++y) row(y);
  for (int y = h_ - 1; y > split_y; --y) row(y);
}

void VoxelFigure::draw_shadow(QuadBatch& out, const Vec3& foot, float foot_x, float foot_y, float sx,
                              float sy, SDL_FColor col) const {
  constexpr float kRight = 0.30f, kBack = 0.42f;
  for (int y = 0; y < h_; ++y)
    for (int x = 0; x < w_; ++x) {
      if (at(x, y).color == kNone) continue;
      int e = x;
      while (e + 1 < w_ && at(e + 1, y).color != kNone) ++e;
      const float hi = foot.y + (foot_y - float(y)) * sy, lo = hi - sy;
      if (hi > 0) {
        const float l = std::max(0.0f, lo);
        const float xa = foot.x + (float(x) - foot_x) * sx, xb = foot.x + (float(e + 1) - foot_x) * sx;
        const float zh = std::max(0.0f, foot.z - hi * kBack), zl = std::max(0.0f, foot.z - l * kBack);
        if (zl > zh) out.quad({xa + hi * kRight, 0, zh}, {xb + hi * kRight, 0, zh}, {xb + l * kRight, 0, zl}, {xa + l * kRight, 0, zl}, col);
      }
      x = e;
    }
}

}  // namespace apo
