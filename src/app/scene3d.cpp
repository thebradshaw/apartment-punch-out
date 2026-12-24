#include "app/scene3d.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

#include "app/video.h"
#include "core/palette.h"

namespace apo {

namespace {
constexpr float kDeg = 3.14159265f / 180.0f;
constexpr float kDist = 400;        // straight-on eye distance, in NES pixels
constexpr float kRingPitch = 27 * kDeg;
constexpr float kRingHalf = 158;    // half the ring's width at the back ropes
constexpr float kCrowdZ = -26, kWallZ = -60;
constexpr int kMatTopLine = 80;     // picture row where the mat meets the crowd
constexpr int kMatFrontLine = 236;
constexpr uint8_t kNone = VoxelFigure::kNone;

struct View { const char* name; float yaw, pitch, zoom; };
constexpr View kViews[] = {
    {"Front row", -13 * kDeg, -7 * kDeg, 1.05f},
    {"Straight on", 0, 0, 1.0f},
    {"Corner", -24 * kDeg, -3 * kDeg, 1.0f},
    {"Other corner", 24 * kDeg, -3 * kDeg, 1.0f},
    {"Ringside", -10 * kDeg, -15 * kDeg, 1.12f},
    {"Balcony", 0, 14 * kDeg, 0.92f},
};
constexpr int kViewCount = int(sizeof kViews / sizeof kViews[0]);

uint32_t argb(uint8_t c) { return 0xFF000000u | kNesPalette[c & 63]; }
bool is_black(uint8_t c) { return kNesPalette[c & 63] == 0; }

// The straight-on ring camera, in picture coordinates: it sees the floor at
// picture row 80 as z = 0.
Camera ring_camera() {
  Camera c;
  c.pitch = kRingPitch;
  c.dist = c.focal = kDist;
  c.cx = 128;
  c.cy = 120;
  c.prepare();
  c.pivot.z = -c.on_floor(128, kMatTopLine).z;
  c.prepare();
  return c;
}
}  // namespace

Scene3D::Scene3D() {
  reset_view();
  yaw_now_ = yaw_;
  pitch_now_ = pitch_;
  zoom_now_ = zoom_;
}

void Scene3D::limit() {
  yaw_ = std::clamp(yaw_, -38 * kDeg, 38 * kDeg);
  pitch_ = std::clamp(pitch_, -20 * kDeg, 35 * kDeg);
  zoom_ = std::clamp(zoom_, 0.7f, 1.8f);
}

const char* Scene3D::next_view(int dir) {
  view_ = (view_ + dir + kViewCount) % kViewCount;
  yaw_ = kViews[view_].yaw;
  pitch_ = kViews[view_].pitch;
  zoom_ = kViews[view_].zoom;
  return kViews[view_].name;
}

void Scene3D::reset_view() {
  view_ = 1;
  next_view(-1);
}

void Scene3D::release() {
  for (SDL_Texture*& t : layer_tex_) { if (t) SDL_DestroyTexture(t); t = nullptr; }
  if (target_) SDL_DestroyTexture(target_);
  if (filter_tex_) SDL_DestroyTexture(filter_tex_);
  target_ = filter_tex_ = nullptr;
  tex_w_ = tex_h_ = target_w_ = target_h_ = 0;
  filter_kind_ = -1;
  last_ns_ = 0;
  dirty_ = true;
}

void Scene3D::update(const Ppu& ppu, const Settings& s) {
  // As wide as the picture can be continued, so that turning it brings more
  // of it into view.
  margin_ = Ppu::kSide;
  cw_ = 256 + 2 * margin_;
  canvas_.resize(size_t(cw_) * 240);
  for (int y = 0; y < 240; ++y)
    std::copy_n(ppu.background() + y * 256, 256, canvas_.data() + size_t(y) * cw_ + margin_);
  extender_.extend(ppu, canvas_.data(), cw_);
  const RingView* ring = extender_.ring();
  ring_ = ring != nullptr;
  if (ring_) update_ring(ppu, *ring);
  else update_relief(ppu, s.crop_overscan ? 8 : 0);
  dirty_ = true;
}

// ---------------------------------------------------------------- the fight

void Scene3D::update_ring(const Ppu& ppu, const RingView& ring) {
  const std::vector<uint8_t>& scene = ring.layer();
  auto px = [&](int x, int y) { return scene[size_t(y) * cw_ + std::clamp(x + margin_, 0, cw_ - 1)]; };

  // The mat's colour, from the first line that shows it.
  for (int y = 100; y < 236; ++y)
    if (ring.mat(y) >= 0) { mat_color_ = uint8_t(ring.mat(y)); break; }

  // Ropes are the lines of the crowd rows that are one bright colour.
  ropes_.clear();
  bool rope_row[240] = {};
  for (int y = 48; y < 79; ++y) {
    const uint8_t c = px(0, y);
    if (is_black(c)) continue;
    bool flat = true;
    for (int x = -margin_; x < 256 + margin_ && flat; ++x) flat = px(x, y) == c;
    if (!flat) continue;
    rope_row[y] = true;
    if (!ropes_.empty() && ropes_.back().y == y - 1) ropes_.back().color[1] = c;
    else ropes_.push_back({y, {c, c}});
  }

  // Back strip: the wall (48 more rows above the picture, for low angles)
  // and the crowd, continued far past the picture. Both repeat every 64.
  layer_w_ = kStripW;
  layer_h_ = kStripH;
  for (auto& l : layer_px_) l.assign(size_t(kStripW) * kStripH, 0);
  const int half = kStripW / 2;
  for (int sy = 0; sy < kStripH; ++sy) {
    const int y = sy < kStripTop ? (sy & 7) : sy - kStripTop;
    int from = y;
    while (from > 48 && rope_row[from]) --from;  // people behind the ropes
    if (rope_row[y]) from = std::max(48, from - (y & 1));
    for (int i = 0; i < kStripW; ++i) {
      int x = i - half + 128;
      if (y < 48) {  // plain wall repeats every tile
        if (x < 0 || x > 255) x = -margin_ + ((x + margin_) & 7);
      } else {       // the crowd every 8 tiles
        while (x < -margin_) x += 64;
        while (x >= 256 + margin_) x -= 64;
      }
      const uint8_t c = px(x, from);
      const size_t at = size_t(sy) * kStripW + i;
      if (y < 48) {
        layer_px_[0][at] = argb(c);
        if (sy < kStripTop || x < 0 || x > 255) continue;
        // Score boxes: tiles that differ from the plain wall of their row.
        const int tx = x & ~7, ty = y & ~7;
        bool box = false;
        for (int k = 0; k < 64 && !box; ++k)
          box = px(tx + k % 8, ty + k / 8) != px(-margin_ + ((k % 8 + margin_) & 7), ty + k / 8);
        if (box) {
          layer_px_[1][at] = argb(c);
          layer_px_[0][at] = argb(px(-margin_ + ((x + margin_) & 7), y));  // plain wall behind
        }
      } else {
        layer_px_[0][at] = 0xFF000000u;
        if (!is_black(c)) layer_px_[2][at] = argb(c);
      }
    }
  }

  // The left ring post, row by row, in the game's colours.
  for (int r = 0; r < 32; ++r) {
    const uint8_t* line = ppu.background() + (48 + r) * 256;
    int best = 0;
    post_[r] = 0x0F;
    for (int x = 8; x < 17; ++x) {
      const int n = int(std::count(line + 8, line + 17, line[x]));
      if (!is_black(line[x]) && n > best) { best = n; post_[r] = line[x]; }
    }
  }

  // Everyone in the ring.
  last_figures_.swap(figures_);
  figures_.clear();
  std::vector<uint8_t> people(size_t(cw_) * 240, kNone);
  for (int y = kMatTopLine; y < 240; ++y) {
    const int mat = ring.mat(y);
    if (mat < 0) continue;
    for (int i = 0; i < cw_; ++i) {
      const uint8_t c = scene[size_t(y) * cw_ + i];
      if (c != mat) people[size_t(y) * cw_ + i] = c;
    }
  }
  find_figures(people, false);
  std::fill(people.begin(), people.end(), kNone);
  // The top 16 lines hold only sprites the game has parked out of sight.
  for (int y = 16; y < 240; ++y) {
    std::copy_n(ppu.sprite_layer() + y * 256, 256, people.data() + size_t(y) * cw_ + margin_);
    std::copy_n(ppu.sprite_overhang(y), 8, people.data() + size_t(y) * cw_ + margin_ + 256);
  }
  find_figures(people, true);
  settle_figures();
}

void Scene3D::find_figures(const std::vector<uint8_t>& px, bool sprite) {
  // Groups pixels that are within a few pixels of each other, on a grid of
  // 4x4 blocks, so a glove or a speech bubble stays with its owner.
  constexpr int kB = 4;
  const int gw = (cw_ + kB - 1) / kB, gh = 240 / kB;
  std::vector<int> grid(size_t(gw) * gh, 0);  // 0 empty, -1 used, else group
  for (int y = 0; y < 240; ++y)
    for (int x = 0; x < cw_; ++x)
      if (px[size_t(y) * cw_ + x] != kNone) grid[size_t(y / kB) * gw + x / kB] = -1;
  struct Group { int area = 0, x0 = 9999, y0 = 9999, x1 = -1, y1 = -1; };
  std::vector<Group> groups(1);
  std::vector<int> stack;
  for (int start = 0; start < gw * gh; ++start) {
    if (grid[start] != -1) continue;
    const int id = int(groups.size());
    groups.emplace_back();
    grid[start] = id;
    stack.assign(1, start);
    while (!stack.empty()) {
      const int at = stack.back(), gx = at % gw, gy = at / gw;
      stack.pop_back();
      for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
          const int nx = gx + dx, ny = gy + dy;
          if (nx < 0 || ny < 0 || nx >= gw || ny >= gh || grid[size_t(ny) * gw + nx] != -1) continue;
          grid[size_t(ny) * gw + nx] = id;
          stack.push_back(ny * gw + nx);
        }
    }
  }
  auto group_of = [&](int x, int y) { return grid[size_t(y / kB) * gw + x / kB]; };
  for (int y = 0; y < 240; ++y)
    for (int x = 0; x < cw_; ++x) {
      if (px[size_t(y) * cw_ + x] == kNone) continue;
      Group& g = groups[group_of(x, y)];
      ++g.area;
      g.x0 = std::min(g.x0, x); g.x1 = std::max(g.x1, x);
      g.y0 = std::min(g.y0, y); g.y1 = std::max(g.y1, y);
    }
  // Small loose bits (stars, sweat) go with the nearest person.
  const int n = int(groups.size());
  std::vector<int> owner(n);
  for (int i = 1; i < n; ++i) {
    owner[i] = i;
    if (groups[i].area >= 150) continue;
    int best = 60;
    for (int j = 1; j < n; ++j) {
      if (groups[j].area < 150) continue;
      const int dx = std::max({0, groups[j].x0 - groups[i].x1, groups[i].x0 - groups[j].x1});
      const int dy = std::max({0, groups[j].y0 - groups[i].y1, groups[i].y0 - groups[j].y1});
      if (std::max(dx, dy) < best) { best = std::max(dx, dy); owner[i] = j; }
    }
    // Camera flashes in the crowd belong to nobody.
    if (sprite && groups[i].y1 < kMatTopLine && best > 8) owner[i] = i;
  }
  for (int g = 1; g < n; ++g) {
    if (owner[g] != g || !groups[g].area) continue;
    if (sprite && groups[g].area < 150 && groups[g].y1 < 48) continue;
    Group all = groups[g];
    for (int j = 1; j < n; ++j)
      if (owner[j] == g) {
        all.x0 = std::min(all.x0, groups[j].x0); all.x1 = std::max(all.x1, groups[j].x1);
        all.y0 = std::min(all.y0, groups[j].y0); all.y1 = std::max(all.y1, groups[j].y1);
      }
    const int w = all.x1 - all.x0 + 1, h = all.y1 - all.y0 + 1;
    std::vector<uint8_t> cut(size_t(w) * h, kNone);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const uint8_t c = px[size_t(all.y0 + y) * cw_ + all.x0 + x];
        if (c != kNone && owner[group_of(all.x0 + x, all.y0 + y)] == g) cut[size_t(y) * w + x] = c;
      }
    Figure& f = figures_.emplace_back();
    // Poses last several frames, so most figures are already built.
    for (Figure& old : last_figures_)
      if (old.body.same_as(cut, w, h)) { f.body = std::move(old.body); break; }
    f.body.build(cut, w, h);
    f.x0 = all.x0 - margin_;
    f.y0 = all.y0;
    f.foot_y = groups[g].y1 + 1;
    f.foot_x = float(groups[g].x0 + groups[g].x1 + 1) / 2 - float(margin_);
    f.sprite = sprite;
    f.flat = sprite && f.foot_y <= kMatTopLine && groups[g].area < 150;
  }
}

void Scene3D::settle_figures() {
  for (Track& t : tracks_) t.seen = false;
  for (Figure& f : figures_) {
    f.ground_y = float(std::max(f.foot_y, kMatTopLine + 1));
    if (f.flat) continue;
    Track* best = nullptr;
    for (Track& t : tracks_)
      if (!t.seen && t.sprite == f.sprite && std::abs(t.x - f.foot_x) < 48 &&
          (!best || std::abs(t.x - f.foot_x) < std::abs(best->x - f.foot_x)))
        best = &t;
    if (!best) {
      tracks_.push_back({f.foot_x, f.ground_y, f.sprite, true});
      continue;
    }
    // Moving down the picture is a step forward at once. Moving up starts as
    // a hop and settles into a step back.
    const float rise = best->ground - f.ground_y;
    if (rise > 0 && rise < 40) f.ground_y = best->ground - std::max(0.4f, rise * 0.10f);
    *best = {f.foot_x, f.ground_y, f.sprite, true};
  }
  std::erase_if(tracks_, [](const Track& t) { return !t.seen; });
}

void Scene3D::draw_strip(const Camera& base, SDL_Texture* tex, float z, int y0, int y1, float light,
                         SDL_FPoint move) {
  // Sized so that, straight on, it lines up with the 2D picture.
  const float mid = float(y0 + y1) / 2;
  const float sx = base.on_plane(129, mid, z).x - base.on_plane(128, mid, z).x;
  constexpr int kStep = 32;
  const int rows = std::max(1, (y1 - y0 + 15) / 16);
  for (int r = 0; r < rows; ++r) {
    const float ya = float(y0) + float((y1 - y0) * r) / float(rows), yb = float(y0) + float((y1 - y0) * (r + 1)) / float(rows);
    const float wa = base.on_plane(128, ya, z).y + move.y, wb = base.on_plane(128, yb, z).y + move.y;
    // The strip's ends match up, so it carries on past them.
    for (int i = -256; i < kStripW + 256; i += kStep) {
      const int from = (i + kStripW) % kStripW;
      const float xa = float(i - kStripW / 2) * sx + move.x, xb = float(i + kStep - kStripW / 2) * sx + move.x;
      const float u0 = float(from) / kStripW, u1 = float(from + kStep) / kStripW;
      const float v0 = (ya + kStripTop) / kStripH, v1 = (yb + kStripTop) / kStripH;
      const Vec3 p[4] = {{xa, wa, z}, {xb, wa, z}, {xb, wb, z}, {xa, wb, z}};
      const SDL_FPoint uv[4] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
      batch_.quad_tex(p, uv, {light, light, light, 1}, tex);
    }
  }
}

void Scene3D::draw_ring(const Camera& base, const Camera& cam) {
  const float back_scale = base.on_plane(129, 64, 0).x - base.on_plane(128, 64, 0).x;
  const float W = kRingHalf * back_scale;
  const float zf = base.on_floor(128, kMatFrontLine).z;
  const SDL_FColor black{0, 0, 0, 1};

  // Hall: dark floor, the wall and its raised score boxes, the crowd.
  constexpr float kHallY = -46;
  const SDL_FColor dim = nes_color(mat_color_, 0.10f), dark = nes_color(mat_color_, 0.03f);
  {
    const Vec3 p[4] = {{-900, kHallY, kWallZ}, {900, kHallY, kWallZ}, {900, kHallY, zf + 120}, {-900, kHallY, zf + 120}};
    const SDL_FColor c[4] = {dark, dark, dim, dim};
    batch_.quad_shaded(p, c);
  }
  const float wall_foot = base.on_plane(128, 47, kWallZ).y;
  batch_.quad({-900, wall_foot, kWallZ}, {900, wall_foot, kWallZ}, {900, kHallY, kWallZ}, {-900, kHallY, kWallZ}, black);
  draw_strip(base, layer_tex_[0], kWallZ, -kStripTop, 47, 0.92f);
  const float crowd_foot = base.on_plane(128, 80, kCrowdZ).y;
  batch_.quad({-900, crowd_foot, kCrowdZ}, {900, crowd_foot, kCrowdZ}, {900, kHallY, kCrowdZ}, {-900, kHallY, kCrowdZ}, black);
  draw_strip(base, layer_tex_[0], kCrowdZ, 47, 80, 1);
  constexpr int kCrowdDepth = 5;
  for (int i = 1; i <= kCrowdDepth; ++i)
    draw_strip(base, layer_tex_[2], kCrowdZ + float(i), 47, 80, i == kCrowdDepth ? 1.0f : 0.35f + 0.05f * float(i));

  // The score boxes slide along the wall to stay where the 2D picture has
  // them, so that no angle hides the hearts or the clock behind anyone. Seen
  // from high up that is in front of the ropes.
  const float unit = cam.focal / cam.dist;
  const float box_x = cam.cx, box_y = cam.cy + (28 - 120) * unit / std::max(1.0f, zoom_now_);
  float box_z = kWallZ;
  if (cam.on_plane(box_x, box_y, box_z).y < base.on_plane(128, 28, box_z).y - 4) box_z = 4;
  const bool boxes_in_front = box_z > 0;
  const Vec3 home = base.on_plane(128, 28, box_z), seen = cam.on_plane(box_x, box_y, box_z);
  constexpr int kBoxDepth = 7;
  auto score_boxes = [&] {
    for (int i = 1; i <= kBoxDepth; ++i)
      draw_strip(base, layer_tex_[1], box_z + float(i), 0, 47, i == kBoxDepth ? 1.0f : 0.5f, {seen.x - home.x, seen.y - home.y});
  };
  if (!boxes_in_front) score_boxes();

  auto stand = [&](const Figure& f, float z) {
    struct Placed { Vec3 foot; float s, sy; } p;
    p.foot = base.on_plane(f.foot_x, float(f.foot_y), z);
    p.s = base.on_plane(f.foot_x + 1, float(f.foot_y), z).x - p.foot.x;
    const float top = float(std::min(f.y0, f.foot_y - 1));
    p.sy = (base.on_plane(f.foot_x, top, z).y - p.foot.y) / (float(f.foot_y) - top);
    return p;
  };
  for (const Figure& f : figures_)
    if (f.flat) {
      const auto p = stand(f, kCrowdZ + 12);
      f.body.draw(batch_, cam, p.foot, f.foot_x - float(f.x0), float(f.foot_y - f.y0), p.s, p.sy, 0.5f * p.s);
    }

  // The ring: a raised platform whose mat is brightest in the middle.
  constexpr float kEdge = 14;  // mat beyond the ropes
  const float mx0 = -W - kEdge, mx1 = W + kEdge, mz0 = -10, mz1 = zf + 60;
  constexpr int kGrid = 16;
  auto mat_light = [&](float x, float z) {
    const float dx = x / W, dz = (z - zf * 0.45f) / (zf * 0.75f);
    return 1.0f - 0.28f * std::min(1.0f, (dx * dx + dz * dz) * 0.5f);
  };
  for (int gz = 0; gz < kGrid; ++gz)
    for (int gx = 0; gx < kGrid; ++gx) {
      const float xa = mx0 + (mx1 - mx0) * gx / kGrid, xb = mx0 + (mx1 - mx0) * (gx + 1) / kGrid;
      const float za = mz0 + (mz1 - mz0) * gz / kGrid, zb = mz0 + (mz1 - mz0) * (gz + 1) / kGrid;
      const Vec3 p[4] = {{xa, 0, za}, {xb, 0, za}, {xb, 0, zb}, {xa, 0, zb}};
      SDL_FColor c[4];
      for (int k = 0; k < 4; ++k) c[k] = nes_color(mat_color_, mat_light(p[k].x, p[k].z));
      batch_.quad_shaded(p, c);
    }
  batch_.quad({mx0, 0, mz1}, {mx1, 0, mz1}, {mx1, kHallY, mz1}, {mx0, kHallY, mz1}, nes_color(mat_color_, 0.42f));

  // Where everyone stands. The game decides who is in front by drawing
  // order, so Mac is kept nearer than an opponent who lunges past his feet.
  struct Placed { const Figure* f; float z; };
  std::vector<Placed> order;
  float mac_z = 1e9f;
  for (const Figure& f : figures_) {
    if (f.flat) continue;
    const float z = std::max(3.0f, base.on_floor(128, f.ground_y).z);
    order.push_back({&f, z});
    if (!f.sprite && f.foot_x < 150) mac_z = std::min(mac_z, z);
  }
  for (Placed& p : order)
    if (p.f->sprite && p.z > mac_z - 34) p.z = std::max(3.0f, mac_z - 34);
  std::sort(order.begin(), order.end(), [](const Placed& a, const Placed& b) { return a.z < b.z; });

  for (const Placed& o : order) {
    const auto p = stand(*o.f, o.z);
    o.f->body.draw_shadow(batch_, p.foot, o.f->foot_x - float(o.f->x0), float(o.f->foot_y - o.f->y0), p.s, p.sy,
                          nes_color(mat_color_, 0.64f * mat_light(p.foot.x, p.foot.z)));
  }

  // Ropes and posts. The near corners are only drawn where they can't get
  // between the camera and the fight.
  const Vec3 eye = cam.eye();
  auto height = [&](float line) { return base.on_plane(128, line, 0).y; };
  auto post = [&](float x, float z) {
    for (int r = 31; r >= 0;) {
      int e = r;
      while (e > 0 && post_[e - 1] == post_[r]) --e;
      if (!is_black(post_[r])) {
        const bool pad = r - e < 5 && r < 30 && e > 1;  // corner pads are short bands
        const float half = pad ? 5.5f : 3.6f;
        batch_.box({x - half, std::max(0.0f, height(float(48 + r + 1))), z - half}, {x + half, height(float(48 + e)), z + half}, nes_color(post_[r]));
      }
      r = e - 1;
    }
  };
  post(-W, 0);
  post(W, 0);
  // Lowest first when seen from above.
  for (size_t i = ropes_.size(); i-- > 0;) {
    const Rope& r = ropes_[i];
    batch_.box({-W + 3, height(float(r.y + 2)), -1}, {W - 3, height(float(r.y)), 1}, nes_color(r.color[0]));
  }
  for (int side : {-1, 1}) {
    const float x = float(side) * W;
    if (float(side) * eye.x > W - 6) continue;  // looking in from outside
    for (size_t i = ropes_.size(); i-- > 0;) {
      const Rope& r = ropes_[i];
      batch_.box({x - 1, height(float(r.y + 2)), 3}, {x + 1, height(float(r.y)), zf}, nes_color(r.color[0], 0.95f));
    }
    if (eye.z > zf + 30) post(x, zf);
  }
  if (boxes_in_front) score_boxes();

  for (const Placed& o : order) {
    const auto p = stand(*o.f, o.z);
    o.f->body.draw(batch_, cam, p.foot, o.f->foot_x - float(o.f->x0), float(o.f->foot_y - o.f->y0), p.s, p.sy, p.s);
  }
}

// ---------------------------------------------------------- the other screens

void Scene3D::update_relief(const Ppu& ppu, int hidden) {
  figures_.clear();
  tracks_.clear();
  layer_w_ = cw_;
  layer_h_ = 240;
  for (auto& l : layer_px_) l.assign(size_t(cw_) * 240, 0);
  // The backdrop is whatever the game shows where nothing is drawn.
  int backdrop = -1;
  const uint8_t* index = ppu.background_index();
  for (int i = 0; i < 256 * 240 && backdrop < 0; ++i)
    if (!index[i]) backdrop = ppu.background()[i];
  const uint32_t base = argb(uint8_t(std::max(0, backdrop)));
  for (int line = 0; line < 240; ++line)
    for (int i = 0; i < cw_; ++i) {
      const size_t at = size_t(line) * cw_ + i;
      // Lines a TV would hide repeat the nearest visible one.
      const int y = std::clamp(line, hidden, 239 - hidden);
      const uint8_t c = canvas_[size_t(y) * cw_ + i];
      layer_px_[0][at] = base;
      if (c != backdrop) layer_px_[1][at] = argb(c);
      const int x = i - margin_;
      if (y != line) continue;
      if (x >= 0 && x < 256 && ppu.sprite_owner()[y * 256 + x])
        layer_px_[2][at] = argb(ppu.frame()[y * 256 + x]);
      else if (x >= 256 && x < 264 && ppu.sprite_overhang(y)[x - 256] != 0xFF)
        layer_px_[2][at] = argb(ppu.sprite_overhang(y)[x - 256]);
    }
  edge_color_ = base;

  const int gw = (cw_ + kCell - 1) / kCell, gh = 240 / kCell;
  for (int l = 1; l < 3; ++l) {
    cover_[l].assign(size_t(gw) * gh, kEmpty);
    for (int gy = 0; gy < gh; ++gy)
      for (int gx = 0; gx < gw; ++gx) {
        int filled = 0;
        for (int y = 0; y < kCell; ++y)
          for (int x = 0; x < kCell; ++x)
            filled += layer_px_[l][size_t(gy * kCell + y) * cw_ + gx * kCell + x] != 0;
        cover_[l][size_t(gy) * gw + gx] = filled == 0 ? kEmpty : filled == kCell * kCell ? kFull : kPartly;
      }
  }
}

void Scene3D::draw_relief() {
  const int gw = cw_ / kCell, gh = 240 / kCell;
  auto cover = [&](int layer, int gx, int gy) {
    return cover_[layer][size_t(std::clamp(gy, 0, gh - 1)) * gw + std::clamp(gx, 0, gw - 1)];
  };
  // Below the top sheet only the edges of things can be seen.
  auto needed = [&](int layer, int gx, int gy, bool top) {
    if (cover(layer, gx, gy) == kEmpty) return false;
    if (top) return true;
    for (int k = 0; k < 9; ++k)
      if (cover(layer, gx + k % 3 - 1, gy + k / 3 - 1) != kFull) return true;
    return false;
  };
  auto sheet = [&](int layer, float z, float light, bool top) {
    SDL_Texture* tex = layer_tex_[layer];
    constexpr int kStep = kCell;
    // One extra step all round repeats the outermost pixels, so a turned
    // picture still reaches the corners of the screen.
    for (int gy = -1; gy <= 240 / kStep; ++gy)
      for (int gx = -1; gx <= (cw_ + kStep - 1) / kStep; ++gx) {
        if (!needed(layer, gx, gy, top)) continue;
        const bool out_x = gx < 0 || gx * kStep >= cw_, out_y = gy < 0 || gy * kStep >= 240;
        auto pos = [](int g, int n) { return g < 0 ? -160.0f : g * kStep > n ? float(n + 160) : float(std::min(g * kStep, n)); };
        const float xa = pos(gx, cw_), xb = out_x && gx > 0 ? float(cw_ + 160) : float(std::min((gx + 1) * kStep, cw_));
        const float ya = pos(gy, 240), yb = out_y && gy > 0 ? 400.0f : float(std::min((gy + 1) * kStep, 240));
        auto u = [&](float x) { return std::clamp(x, 0.5f, float(cw_) - 0.5f) / float(cw_); };
        auto v = [&](float y) { return std::clamp(y, 0.5f, 239.5f) / 240.0f; };
        const float ua = out_x ? u(gx < 0 ? 0 : float(cw_)) : xa / float(cw_), ub = out_x ? ua : xb / float(cw_);
        const float va = out_y ? v(gy < 0 ? 0 : 240) : ya / 240, vb = out_y ? va : yb / 240;
        const float ox = -128 - float(margin_);
        const Vec3 p[4] = {{xa + ox, 120 - ya, z}, {xb + ox, 120 - ya, z}, {xb + ox, 120 - yb, z}, {xa + ox, 120 - yb, z}};
        const SDL_FPoint uv[4] = {{ua, va}, {ub, va}, {ub, vb}, {ua, vb}};
        batch_.quad_tex(p, uv, {light, light, light, 1}, tex);
      }
  };
  constexpr int kRaise = 8, kSpriteRaise = 14;
  for (int i = 1; i <= kRaise; ++i) sheet(1, float(i), i == kRaise ? 1.0f : 0.45f, i == kRaise);
  for (int i = kRaise + 1; i <= kSpriteRaise; ++i) sheet(2, float(i), i == kSpriteRaise ? 1.0f : 0.55f, i == kSpriteRaise);
}

// ------------------------------------------------------------------- output

void Scene3D::upload(SDL_Renderer* ren) {
  if (tex_w_ != layer_w_ || tex_h_ != layer_h_) {
    for (SDL_Texture*& t : layer_tex_) {
      if (t) SDL_DestroyTexture(t);
      t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, layer_w_, layer_h_);
      SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
      SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    }
    tex_w_ = layer_w_;
    tex_h_ = layer_h_;
    dirty_ = true;
  }
  if (!dirty_) return;
  for (int i = 0; i < 3; ++i) SDL_UpdateTexture(layer_tex_[i], nullptr, layer_px_[i].data(), layer_w_ * 4);
  dirty_ = false;
}

void Scene3D::draw_filter(SDL_Renderer* ren, const Settings& s, int out_w, int out_h) {
  if (s.filter == Filter::None) return;
  // The same 3x3 cell as the 2D filters, as a multiplying pattern.
  if (filter_kind_ != int(s.filter)) {
    if (filter_tex_) SDL_DestroyTexture(filter_tex_);
    filter_tex_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 3, 3);
    static constexpr int kRow[3] = {255, 240, 135};
    uint32_t px[9];
    for (int i = 0; i < 9; ++i) {
      const int v = kRow[i / 3], low = s.filter == Filter::Crt ? v * 3 / 4 : v;
      const int r = i % 3 == 0 ? v : low, g = i % 3 == 1 ? v : low, b = i % 3 == 2 ? v : low;
      px[i] = 0xFF000000u | uint32_t(r << 16 | g << 8 | b);
    }
    SDL_UpdateTexture(filter_tex_, nullptr, px, 12);
    SDL_SetTextureScaleMode(filter_tex_, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(filter_tex_, SDL_BLENDMODE_MOD);
    filter_kind_ = int(s.filter);
  }
  const float cell = float(out_h) / float(VideoComposer::lines(s));
  const SDL_FRect all{0, 0, float(out_w), float(out_h)};
  SDL_RenderTextureTiled(ren, filter_tex_, nullptr, cell / 3.0f, &all);
}

void Scene3D::draw(SDL_Renderer* ren, const Settings& s, int out_w, int out_h) {
  if (canvas_.empty() || out_w <= 0 || out_h <= 0) return;
  const Uint64 now = SDL_GetTicksNS();
  const float dt = last_ns_ ? std::min(0.1f, float(now - last_ns_) * 1e-9f) : 0;
  last_ns_ = now;
  clock_ += dt;
  yaw_ += steer_x_ * dt * 70 * kDeg;
  pitch_ += steer_y_ * dt * 50 * kDeg;
  zoom_ *= std::exp(steer_zoom_ * dt);
  limit();
  const float ease = dt > 0 ? 1.0f - std::exp(-dt * 9) : 1.0f;
  yaw_now_ += (yaw_ - yaw_now_) * ease;
  pitch_now_ += (pitch_ - pitch_now_) * ease;
  zoom_now_ += (zoom_ - zoom_now_) * ease;

  // Drawn larger and scaled down, which smooths the edges.
  slow_frames_ = dt > 1.0f / 54 ? slow_frames_ + 1 : 0;
  if (slow_frames_ >= 30 && smooth_ > 1) {
    smooth_ -= 0.5f;
    slow_frames_ = 0;
  }
  const float over = std::clamp(2400.0f / float(out_h), 1.0f, smooth_);
  const int tw = int(float(out_w) * over), th = int(float(out_h) * over);
  if (!target_ || tw != target_w_ || th != target_h_) {
    if (target_) SDL_DestroyTexture(target_);
    target_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, tw, th);
    SDL_SetTextureScaleMode(target_, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(target_, SDL_BLENDMODE_NONE);
    target_w_ = tw;
    target_h_ = th;
  }
  upload(ren);

  const Camera base = ring_camera();
  Camera cam;
  if (ring_) cam = base;
  const float drift = drift_ ? 1.0f : 0.0f;
  const float sway = ring_ ? 1.5f : 5.0f;
  const float turn = ring_ ? 1.0f : 0.5f;  // lettering is hard to read from the side
  cam.dist = kDist;
  cam.yaw = yaw_now_ * turn + drift * sway * kDeg * std::sin(clock_ * 0.55f);
  cam.pitch = (ring_ ? kRingPitch : 0) + pitch_now_ * turn + drift * sway * 0.3f * kDeg * std::sin(clock_ * 0.37f);
  cam.aspect = VideoComposer::pixel_aspect(s);
  cam.cx = float(tw) / 2;
  cam.cy = float(th) / 2;
  // The picture's height fills the screen unless that would cut off the
  // original 256 columns.
  const float fit = std::min(float(th) / float(VideoComposer::lines(s)), float(tw) / (264 * cam.aspect));
  cam.focal = kDist * fit * zoom_now_ * (ring_ ? 1.0f : 1.02f);
  cam.prepare();

  SDL_Texture* before = SDL_GetRenderTarget(ren);
  SDL_SetRenderTarget(ren, target_);
  const uint32_t clear = ring_ ? 0 : edge_color_;
  SDL_SetRenderDrawColor(ren, Uint8(clear >> 16), Uint8(clear >> 8), Uint8(clear), 255);
  SDL_RenderClear(ren);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
  batch_.begin(ren, cam);
  if (ring_) draw_ring(base, cam);
  else draw_relief();
  batch_.flush();
  SDL_SetRenderTarget(ren, before);
  SDL_RenderTexture(ren, target_, nullptr, nullptr);
  draw_filter(ren, s, out_w, out_h);
}

}  // namespace apo
