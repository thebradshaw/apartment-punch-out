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
constexpr uint8_t kInk = 0;  // region number of drawn lines

// Rounds a flat shape: solves for the surface of a soap film blown up over
// each region, whose square root is a half ball over a disc and a half
// cylinder over a limb. Regions don't pull on each other, so each part gets
// a body as deep as it is wide. Coarse grids first, which makes it quick.
void inflate(const std::vector<uint8_t>& region, int w, int h, std::vector<float>& out) {
  std::vector<float> u(region.size(), 0.0f);
  if (w > 12 && h > 12) {
    const int cw = (w + 1) / 2 + 1, ch = (h + 1) / 2 + 1;
    std::vector<uint8_t> coarse(size_t(cw) * ch, 0);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x)
        if (const uint8_t r = region[size_t(y) * w + x]) {
          uint8_t& c = coarse[size_t((y + 1) / 2) * cw + (x + 1) / 2];
          if (!c || r < c) c = r;
        }
    for (int x = 0; x < cw; ++x) coarse[x] = coarse[size_t(ch - 1) * cw + x] = 0;
    for (int y = 0; y < ch; ++y) coarse[size_t(y) * cw] = coarse[size_t(y) * cw + cw - 1] = 0;
    std::vector<float> cu;
    inflate(coarse, cw, ch, cu);
    for (int y = 1; y < h - 1; ++y)
      for (int x = 1; x < w - 1; ++x)
        if (region[size_t(y) * w + x]) u[size_t(y) * w + x] = 4 * cu[size_t((y + 1) / 2) * cw + (x + 1) / 2];
  }
  for (int pass = 0; pass < 14; ++pass)
    for (int y = 1; y < h - 1; ++y)
      for (int x = 1 + ((y + pass) & 1); x < w - 1; x += 2) {
        const size_t i = size_t(y) * w + x;
        const uint8_t r = region[i];
        if (!r) continue;
        float sum = 4;
        for (const size_t n : {i - 1, i + 1, i - w, i + w})
          if (region[n] == r) sum += u[n];
        u[i] += (pass < 10 ? 1.3f : 0.9f) * (sum / 4 - u[i]);  // settle at the end
      }
  out.swap(u);
}
}  // namespace

void VoxelFigure::build(const std::vector<uint8_t>& px, int w, int h) {
  if (same_as(px, w, h)) return;  // the same pose as before
  source_ = px;
  w_ = w;
  h_ = h;
  const int W = w + 2, H = h + 2;
  const size_t n = size_t(W) * H;
  cells_.assign(n, Cell{});
  std::vector<uint8_t> dark(n), broad(n), body(n);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t c = px[size_t(y) * w + x];
      const size_t i = size_t(y + 1) * W + x + 1;
      cells_[i].color = c;
      if (c == kNone) continue;
      body[i] = 1;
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
  auto ink = [&](size_t i) { return dark[i] && !broad[i]; };

  // Parts: patches of one colour between the lines. Specks (a shine on a
  // glove, the white of an eye) belong to the part around them.
  struct Part { int area = 0; float forward = 0; };
  std::vector<Part> parts(1);
  std::vector<int> part(n, 0);
  std::vector<size_t> patch;
  const size_t around[4] = {size_t(-1), 1, size_t(-W), size_t(W)};
  constexpr int kSpeck = 14;
  std::vector<size_t> specks;
  for (size_t start = 0; start < n; ++start) {
    if (!body[start] || ink(start) || part[start]) continue;
    const int id = int(parts.size());
    patch.assign(1, start);
    part[start] = id;
    for (size_t k = 0; k < patch.size(); ++k)
      for (const size_t d : around) {
        const size_t j = patch[k] + d;
        if (!body[j] || ink(j) || part[j] || cells_[j].color != cells_[start].color) continue;
        part[j] = id;
        patch.push_back(j);
      }
    if (int(patch.size()) < kSpeck) {
      for (const size_t i : patch) { part[i] = -1; specks.push_back(i); }
      continue;
    }
    parts.push_back({int(patch.size()), 0});
  }
  for (int pass = 0; pass < 6 && !specks.empty(); ++pass)
    std::erase_if(specks, [&](size_t i) {
      for (const size_t d : around)
        if (part[i + d] > 0) { part[i] = part[i + d]; return true; }
      return false;
    });
  for (const size_t i : specks) part[i] = 0;

  // A smaller part of another colour that lies inside the figure is in front
  // of it: gloves before the chest, trunks around the hips.
  std::vector<int> edge(parts.size()), inside(parts.size());
  for (size_t i = 0; i < n; ++i) {
    if (part[i] <= 0) continue;
    for (const size_t d : around) {
      if (part[i + d] == part[i]) continue;
      ++edge[part[i]];
      // Look across the line, if there is one.
      const size_t j = i + d;
      const size_t across = body[j] && ink(j) ? j + d : j;
      if (across < n && part[across] > 0 && cells_[across].color != cells_[i].color &&
          parts[part[across]].area > parts[part[i]].area)
        ++inside[part[i]];
    }
  }
  for (size_t p = 1; p < parts.size(); ++p)
    if (edge[p]) parts[p].forward = 9.0f * std::min(1.0f, 1.6f * float(inside[p]) / float(edge[p])) *
                                    std::min(1.0f, float(parts[p].area) / 60.0f);

  std::vector<uint8_t> region(n);
  for (size_t i = 0; i < n; ++i) region[i] = part[i] > 0 ? uint8_t((part[i] - 1) % 254 + 1) : kInk;
  std::vector<float> whole, each, height(n), smooth(n);
  inflate(body, W, H, whole);
  inflate(region, W, H, each);
  for (size_t i = 0; i < n; ++i) {
    if (!body[i]) continue;
    const float trunk = 21.0f * std::tanh(0.90f * std::sqrt(std::max(0.0f, whole[i])) / 21.0f);
    const float limb = 12.0f * std::tanh(1.15f * std::sqrt(std::max(0.0f, each[i])) / 12.0f);
    height[i] = 1.0f + trunk + limb + (part[i] > 0 ? parts[part[i]].forward : -1.0f);
  }
  // Lines inside the figure lie just under the surface around them, so that
  // eyes, mouths and muscles still show from the side. The outline stays at
  // the edge.
  for (size_t i = 0; i < n; ++i) {
    if (!body[i]) continue;
    if (ink(i)) {
      float low = 1e9f, sum = 0;
      int count = 0;
      bool outline = false;
      for (int k = 0; k < 9; ++k) {
        const size_t j = i + size_t(W) * size_t(k / 3) + size_t(k % 3) - size_t(W) - 1;
        if (!body[j]) { outline = true; continue; }
        if (ink(j)) continue;
        low = std::min(low, height[j]);
        sum += height[j];
        ++count;
      }
      if (count) height[i] = outline ? std::min(height[i], low - 1.0f) : sum / float(count) - 1.0f;
    }
    height[i] = std::max(0.6f, height[i]);
  }

  // How far the surroundings stick out, for shade in creases and under chins.
  for (int y = 1; y < H - 1; ++y)
    for (int x = 1; x < W - 1; ++x) {
      const size_t i = size_t(y) * W + x;
      if (!body[i]) continue;
      float sum = 0;
      int count = 0;
      for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 1 || ny < 1 || nx >= W - 1 || ny >= H - 1) continue;
          const size_t j = size_t(ny) * W + nx;
          if (body[j]) { sum += height[j]; ++count; }
        }
      smooth[i] = sum / float(count);
    }

  for (int y = 1; y < H - 1; ++y)
    for (int x = 1; x < W - 1; ++x) {
      const size_t i = size_t(y) * W + x;
      Cell& c = cells_[i];
      if (!body[i]) continue;
      c.front = int8_t(std::lround(height[i]));
      c.back = int8_t(-std::lround(0.5f * std::sqrt(std::max(1.0f, whole[i]))));
      // The outline is only a line on the front: behind it the body goes on
      // in the colour just inside.
      c.side = c.color;
      if (ink(i)) {
        float best = whole[i];
        for (int dy = -3; dy <= 3; ++dy)
          for (int dx = -3; dx <= 3; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 1 || ny < 1 || nx >= W - 1 || ny >= H - 1) continue;
            const size_t j = size_t(ny) * W + nx;
            if (body[j] && !ink(j) && whole[j] > best) { best = whole[j]; c.side = cells_[j].color; }
          }
      }
      c.cloth = dark[i] && broad[i];
      // Light from the upper left.
      auto slope = [&](size_t a, size_t b) {
        const float ha = body[a] ? (ink(a) ? height[i] - 0.8f : height[a]) : height[i] - 3;
        const float hb = body[b] ? (ink(b) ? height[i] - 0.8f : height[b]) : height[i] - 3;
        return std::clamp(ha - hb, -4.0f, 4.0f) * 0.34f;
      };
      const float nx = slope(i - 1, i + 1), ny = slope(i + W, i - W);
      const float len = std::sqrt(nx * nx + ny * ny + 1);
      const float lambert = std::max(0.0f, (-0.45f * nx + 0.55f * ny + 0.70f) / len);
      const float crease = std::clamp((smooth[i] - height[i]) * 0.05f, 0.0f, 0.25f);
      // Shadows that gloves, chins and arms throw on what is behind them.
      float shadow = 0;
      for (int k = 2; k <= 9; ++k) {
        const int lx = x - (k * 2 + 1) / 3, ly = y - k;
        if (lx < 1 || ly < 1) break;
        const size_t j = size_t(ly) * W + lx;
        if (body[j]) shadow = std::max(shadow, height[j] - height[i] - 1.5f - 1.1f * float(k));
      }
      const float shade = 1.0f - 0.34f * std::min(1.0f, shadow / 2.5f);
      c.light = uint8_t(std::lround(24 * std::clamp((0.33f + 0.96f * lambert - crease) * shade, 0.28f, 1.15f)));
    }
}

// Black clothes and hair would show no shape at all, so they are lit as a
// very dark grey.
SDL_FColor VoxelFigure::lit(const Cell& c, uint8_t color, float light) {
  if (!c.cloth) return nes_color(color, light);
  const SDL_FColor k = nes_color(color);
  const float add = 0.12f * light * light * std::max(0.0f, 1.0f - 1.5f * std::max({k.r, k.g, k.b}));
  return {std::min(1.0f, k.r * light + add), std::min(1.0f, k.g * light + add), std::min(1.0f, k.b * light + add * 1.15f), 1};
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
      if (n.color == kNone) emit(Z(c.back), lit(c, c.side, light));
      // Steps in a rounded surface take its light, or they would hide its
      // shape when seen from an angle.
      else if (n.front < c.front) emit(Z(n.front), lit(c, c.color, (0.35f + 0.68f * light) * float(c.light) / 24.0f));
    };
    if (ex < float(x)) wall(at(x - 1, y), 0.84f, [&](float b, SDL_FColor k) { out.quad({x0, y0, b}, {x0, y1, b}, {x0, y1, front}, {x0, y0, front}, k); });
    if (ex > float(x + 1)) wall(at(x + 1, y), 0.62f, [&](float b, SDL_FColor k) { out.quad({x1, y0, b}, {x1, y1, b}, {x1, y1, front}, {x1, y0, front}, k); });
    if (ey < float(y)) wall(at(x, y - 1), 0.96f, [&](float b, SDL_FColor k) { out.quad({x0, y0, b}, {x1, y0, b}, {x1, y0, front}, {x0, y0, front}, k); });
    if (ey > float(y + 1)) wall(at(x, y + 1), 0.5f, [&](float b, SDL_FColor k) { out.quad({x0, y1, b}, {x1, y1, b}, {x1, y1, front}, {x0, y1, front}, k); });
  };
  auto face = [&](int a, int b, int y) {  // columns a to b, all alike
    const Cell& c = at(a, y);
    const float z = Z(c.front);
    out.quad({X(a), Y(y), z}, {X(b + 1), Y(y), z}, {X(b + 1), Y(y + 1), z}, {X(a), Y(y + 1), z},
             lit(c, c.color, float(c.light) / 24.0f));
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
