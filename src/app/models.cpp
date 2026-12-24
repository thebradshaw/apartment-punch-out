#include "app/models.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace apo {

namespace {
constexpr float kPi = 3.14159265f;

struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 unit(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 0 ? a * (1 / l) : a; }
V3 rot_x(V3 p, float a) { const float c = std::cos(a), s = std::sin(a); return {p.x, p.y * c - p.z * s, p.y * s + p.z * c}; }
V3 rot_y(V3 p, float a) { const float c = std::cos(a), s = std::sin(a); return {p.x * c + p.z * s, p.y, -p.x * s + p.z * c}; }
V3 rot_z(V3 p, float a) { const float c = std::cos(a), s = std::sin(a); return {p.x * c - p.y * s, p.x * s + p.y * c, p.z}; }

constexpr uint32_t kRed = 0xD22A24, kGreen = 0x1F9A5A, kGold = 0xFAC000, kWhite = 0xF2EEE4, kDark = 0x2C3142,
                   kGrey = 0x9AA0AC, kLight = 0xC9CDD4, kBlue = 0x2F62E0, kSkin = 0xE9A77C, kWood = 0x8A5230;

struct Tri { V3 p[3]; uint32_t color; };
struct P2 { float x, y; };

// A model being put together. x right, y up, z towards the viewer; about
// one unit from the middle to each side.
struct Mesh {
  std::vector<Tri> tris;

  void tri(V3 a, V3 b, V3 c, uint32_t col) { tris.push_back({{a, b, c}, col}); }
  void quad(V3 a, V3 b, V3 c, V3 d, uint32_t col) { tri(a, b, c, col); tri(a, c, d, col); }

  void box(V3 c, V3 h, uint32_t col) {
    auto v = [&](int x, int y, int z) { return V3{c.x + float(x) * h.x, c.y + float(y) * h.y, c.z + float(z) * h.z}; };
    quad(v(-1, -1, 1), v(1, -1, 1), v(1, 1, 1), v(-1, 1, 1), col);
    quad(v(-1, -1, -1), v(1, -1, -1), v(1, 1, -1), v(-1, 1, -1), col);
    quad(v(-1, -1, -1), v(-1, -1, 1), v(-1, 1, 1), v(-1, 1, -1), col);
    quad(v(1, -1, -1), v(1, -1, 1), v(1, 1, 1), v(1, 1, -1), col);
    quad(v(-1, 1, -1), v(1, 1, -1), v(1, 1, 1), v(-1, 1, 1), col);
    quad(v(-1, -1, -1), v(1, -1, -1), v(1, -1, 1), v(-1, -1, 1), col);
  }

  // Spins a profile (radius, height) around the y axis.
  void lathe(const std::vector<P2>& prof, int n, uint32_t col) {
    for (size_t k = 0; k + 1 < prof.size(); ++k)
      for (int i = 0; i < n; ++i) {
        const float a = 2 * kPi * float(i) / float(n), b = 2 * kPi * float(i + 1) / float(n);
        auto at = [&](P2 p, float w) { return V3{p.x * std::cos(w), p.y, p.x * std::sin(w)}; };
        quad(at(prof[k], a), at(prof[k], b), at(prof[k + 1], b), at(prof[k + 1], a), col);
      }
  }

  void ball(V3 c, V3 r, int around, int down, const std::function<uint32_t(int, int)>& col) {
    for (int j = 0; j < down; ++j)
      for (int i = 0; i < around; ++i) {
        auto at = [&](int ii, int jj) {
          const float v = kPi * float(jj) / float(down), u = 2 * kPi * (float(ii) + 0.5f * float(jj & 1)) / float(around);
          return V3{c.x + r.x * std::sin(v) * std::cos(u), c.y + r.y * std::cos(v), c.z + r.z * std::sin(v) * std::sin(u)};
        };
        const V3 a = at(i, j), b = at(i + 1, j), d = at(i, j + 1), e = at(i + 1, j + 1);
        // Rows are offset by half a step, which gives real triangles.
        if (j & 1) { if (j) tri(a, b, e, col(i, j)); tri(a, d, e, col(i, j)); }
        else { if (j) tri(a, b, d, col(i, j)); tri(b, d, e, col(i, j)); }
      }
  }
  void ball(V3 c, V3 r, int around, int down, uint32_t col) { ball(c, r, around, down, [col](int, int) { return col; }); }

  // A flat outline given some thickness.
  void slab(const std::vector<P2>& o, float z0, float z1, uint32_t face, uint32_t side) {
    const size_t n = o.size();
    for (size_t i = 0; i < n; ++i) {
      const P2 a = o[i], b = o[(i + 1) % n];
      quad({a.x, a.y, z0}, {b.x, b.y, z0}, {b.x, b.y, z1}, {a.x, a.y, z1}, side);
    }
    // Ear clipping; outlines here are small.
    std::vector<P2> p = o;
    float area = 0;
    for (size_t i = 0; i < n; ++i) area += o[i].x * o[(i + 1) % n].y - o[(i + 1) % n].x * o[i].y;
    if (area < 0) std::reverse(p.begin(), p.end());
    auto side_of = [](P2 a, P2 b, P2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
    while (p.size() >= 3) {
      size_t cut = p.size();
      for (size_t i = 0; i < p.size() && cut == p.size(); ++i) {
        const P2 a = p[(i + p.size() - 1) % p.size()], b = p[i], c = p[(i + 1) % p.size()];
        if (side_of(a, b, c) <= 1e-7f) continue;
        bool clear = true;
        for (const P2& q : p) {
          if ((q.x == a.x && q.y == a.y) || (q.x == b.x && q.y == b.y) || (q.x == c.x && q.y == c.y)) continue;
          if (side_of(a, b, q) >= 0 && side_of(b, c, q) >= 0 && side_of(c, a, q) >= 0) { clear = false; break; }
        }
        if (clear) cut = i;
      }
      if (cut == p.size()) break;
      const P2 a = p[(cut + p.size() - 1) % p.size()], b = p[cut], c = p[(cut + 1) % p.size()];
      tri({a.x, a.y, z1}, {b.x, b.y, z1}, {c.x, c.y, z1}, face);
      tri({a.x, a.y, z0}, {b.x, b.y, z0}, {c.x, c.y, z0}, side);
      p.erase(p.begin() + long(cut));
    }
  }

  void add(const Mesh& m, const std::function<V3(V3)>& f) {
    for (const Tri& t : m.tris) tris.push_back({{f(t.p[0]), f(t.p[1]), f(t.p[2])}, t.color});
  }
};

std::vector<P2> disc(float r, int n, float cx = 0, float cy = 0) {
  std::vector<P2> o;
  for (int i = 0; i < n; ++i) {
    const float a = 2 * kPi * (float(i) + 0.5f) / float(n);
    o.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
  }
  return o;
}

// Rectangle with cut corners.
std::vector<P2> plate(float w, float h, float c) {
  return {{-w + c, -h}, {w - c, -h}, {w, -h + c}, {w, h - c}, {w - c, h}, {-w + c, h}, {-w, h - c}, {-w, -h + c}};
}

// ---- The objects

void glove(Mesh& m, uint32_t col) {
  m.ball({0.02f, 0.36f, 0.02f}, {0.56f, 0.52f, 0.5f}, 9, 6, col);           // fist
  m.ball({0.03f, 0.1f, 0.0f}, {0.5f, 0.52f, 0.46f}, 9, 6, col);            // palm
  Mesh thumb;
  thumb.ball({0, 0, 0}, {0.17f, 0.34f, 0.2f}, 7, 5, col);
  m.add(thumb, [](V3 p) { return rot_z(p, 0.25f) + V3{-0.48f, 0.16f, 0.26f}; });
  m.lathe({{0.34f, -0.25f}, {0.38f, -0.42f}, {0.4f, -0.44f}}, 9, col);
  m.lathe({{0.4f, -0.44f}, {0.44f, -0.62f}}, 9, kWhite);                    // cuff
  m.lathe({{0.44f, -0.62f}, {0.47f, -0.84f}, {0.36f, -0.86f}, {0.0f, -0.8f}}, 9, col);
}

void globe(Mesh& m, float t) {
  Mesh g;
  g.ball({0, 0, 0}, {0.74f, 0.74f, 0.74f}, 12, 8, [](int i, int j) {
    // A loose map of the world, one letter per tile.
    static const char* land[8] = {"wwwwwwwwwwww", "ggg.gggggggg", "ggg..ggggg..", ".gg..gg.gg..",
                                  "..gg.gg...g.", "..gg.g....gg", "..g.........", "wwwwwwwwwwww"};
    const char c = land[j][i % 12];
    return c == 'w' ? kWhite : c == 'g' ? 0x3BA55Cu : kBlue;
  });
  auto spin = [t](V3 p) { return rot_z(rot_y(p, t * 0.5f), -0.35f); };
  m.add(g, spin);
  // Two gloves going round it, one in each player's colour.
  for (int k = 0; k < 2; ++k) {
    Mesh h;
    glove(h, k ? kGreen : kRed);
    m.add(h, [&](V3 p) {
      const V3 q = rot_z(p, -kPi / 2) * 0.24f + V3{0, 0, 1.02f};
      return rot_z(rot_y(q, t * 1.1f + float(k) * kPi), 0.3f);
    });
  }
}

void cartridge(Mesh& m, bool gold) {
  const uint32_t body = gold ? 0xD9A520 : 0x8C8F98, dark = gold ? 0xA87A10 : 0x6B6E78;
  m.slab({{-0.62f, -0.6f}, {-0.5f, -0.6f}, {-0.5f, -0.72f}, {0.5f, -0.72f}, {0.5f, -0.6f}, {0.62f, -0.6f}, {0.62f, 0.78f}, {-0.62f, 0.78f}},
         -0.11f, 0.11f, body, dark);
  for (int i = 0; i < 5; ++i) m.box({-0.5f, 0.6f - 0.13f * float(i), 0.12f}, {0.07f, 0.03f, 0.02f}, dark);
  m.box({0.1f, 0.18f, 0.115f}, {0.42f, 0.5f, 0.015f}, 0x15202E);            // label
  m.box({0.1f, 0.44f, 0.135f}, {0.36f, 0.07f, 0.01f}, kGold);
  m.box({0.1f, 0.3f, 0.135f}, {0.28f, 0.04f, 0.01f}, kRed);
  Mesh g;
  glove(g, kRed);
  m.add(g, [](V3 p) { return V3{p.x * 0.3f + 0.1f, p.y * 0.3f - 0.02f, p.z * 0.16f + 0.17f}; });
  m.slab({{-0.12f, -0.5f}, {0, -0.62f}, {0.12f, -0.5f}}, 0.1f, 0.125f, dark, dark);
}

void gear(Mesh& m, float t) {
  auto one = [&](float r, int teeth, uint32_t col, uint32_t side) {
    std::vector<P2> o;
    for (int i = 0; i < teeth * 4; ++i) {
      const float a = 2 * kPi * (float(i) + 0.5f) / float(teeth * 4);
      const float q = (i % 4) < 2 ? r : r * 0.78f;
      o.push_back({q * std::cos(a), q * std::sin(a)});
    }
    Mesh g;
    g.slab(o, -0.12f, 0.12f, col, side);
    g.slab(disc(r * 0.42f, 10), 0.12f, 0.17f, side, side);
    g.slab(disc(r * 0.24f, 8), 0.17f, 0.2f, 0x15202E, 0x15202E);
    return g;
  };
  m.add(one(0.6f, 8, kGold, 0xC08A00), [t](V3 p) { return rot_z(p, t * 0.6f) + V3{-0.2f, 0.16f, 0}; });
  m.add(one(0.37f, 6, kRed, 0x9C1C18), [t](V3 p) { return rot_z(p, -t * 0.8f + 0.28f) + V3{0.52f, -0.44f, 0}; });
}

void chip(Mesh& m) {
  m.box({0, 0, 0}, {0.8f, 0.4f, 0.12f}, kDark);
  m.box({0, 0, 0.13f}, {0.62f, 0.26f, 0.01f}, kGold);
  m.box({-0.1f, 0.08f, 0.145f}, {0.4f, 0.04f, 0.01f}, kDark);
  m.box({-0.2f, -0.08f, 0.145f}, {0.3f, 0.04f, 0.01f}, kDark);
  m.slab(disc(0.06f, 7, -0.7f, 0), 0.12f, 0.14f, kGrey, kGrey);
  for (int i = 0; i < 7; ++i)
    for (int s = -1; s <= 1; s += 2) {
      const float x = -0.66f + 0.22f * float(i);
      m.box({x, float(s) * 0.45f, 0}, {0.045f, 0.06f, 0.04f}, kLight);
      m.box({x, float(s) * 0.5f, -0.14f}, {0.045f, 0.025f, 0.16f}, kLight);
    }
}

// The ring as a picture: wall, crowd, ropes, mat and two boxers.
void picture(Mesh& m, float w, float h, float z, float shift = 0) {
  const float d = 0.008f;
  auto bar = [&](float y0, float y1, uint32_t c, float k = 1, float x0 = -1, float x1 = 1) {
    m.box({(x0 + x1) / 2 * w + shift, (y0 + y1) / 2 * h, z + d * k}, {(x1 - x0) / 2 * w, (y1 - y0) / 2 * h, d}, c);
  };
  bar(-1, 0.25f, kBlue);
  bar(0.25f, 0.6f, 0xB4472E);
  bar(0.6f, 1, 0xE8DC8A);
  bar(0.3f, 0.35f, kWhite, 2);
  bar(0.46f, 0.51f, kWhite, 2);
  const float u = h / w;                    // keeps the boxers' shape
  bar(-0.1f, 0.42f, kSkin, 3, -0.16f * u, 0.16f * u);
  bar(0.42f, 0.62f, 0xD9A23A, 3, -0.11f * u, 0.11f * u);
  bar(-0.4f, -0.1f, kWhite, 3, -0.17f * u, 0.17f * u);
  bar(0.12f, 0.3f, kRed, 4, -0.28f * u, -0.08f * u);
  bar(0.12f, 0.3f, kRed, 4, 0.06f * u, 0.26f * u);
  bar(-0.72f, -0.44f, 0x15202E, 5, -0.15f * u, 0.1f * u);
  bar(-0.92f, -0.72f, kGreen, 5, -0.15f * u, 0.1f * u);
}

void flat_tv(Mesh& m, float w, float h, bool stand) {
  m.slab(plate(w + 0.05f, h + 0.05f, 0.03f), -0.05f, 0.05f, 0x1A1E2A, kDark);
  picture(m, w, h, 0.05f);
  if (!stand) return;
  m.box({0, -h - 0.13f, -0.02f}, {0.07f, 0.1f, 0.04f}, kDark);
  m.box({0, -h - 0.24f, 0}, {0.36f, 0.025f, 0.18f}, kDark);
}

void tube_tv(Mesh& m, uint32_t shell, bool antenna, bool lines, float inset) {
  m.slab(plate(0.78f, 0.62f, 0.08f), -0.2f, 0.3f, shell, shell);
  // The tube tapers off behind.
  const std::vector<P2> a = plate(0.72f, 0.56f, 0.08f), b = plate(0.4f, 0.32f, 0.05f);
  for (size_t i = 0; i < a.size(); ++i) {
    const size_t j = (i + 1) % a.size();
    m.quad({a[i].x, a[i].y, -0.2f}, {a[j].x, a[j].y, -0.2f}, {b[j].x, b[j].y, -0.6f}, {b[i].x, b[i].y, -0.6f}, kDark);
  }
  Mesh s;
  s.slab(plate(0.52f, 0.44f, 0.06f), 0.3f, 0.32f, 0x10141E, 0x10141E);
  picture(s, 0.48f * inset, 0.4f * inset, 0.32f);
  if (lines)
    for (int i = 0; i < 9; ++i) s.box({0, -0.36f + 0.09f * float(i), 0.41f}, {0.48f, 0.013f, 0.003f}, 0x10141E);
  m.add(s, [](V3 p) { return V3{p.x - 0.16f, p.y + 0.02f, p.z}; });
  for (int i = 0; i < 2; ++i) m.slab(disc(0.08f, 8, 0.56f, 0.32f - 0.24f * float(i)), 0.3f, 0.37f, kLight, kGrey);
  for (int i = 0; i < 4; ++i) m.box({0.56f, -0.14f - 0.08f * float(i), 0.31f}, {0.11f, 0.018f, 0.015f}, kDark);
  m.box({-0.5f, -0.68f, 0.05f}, {0.06f, 0.07f, 0.12f}, kDark);
  m.box({0.5f, -0.68f, 0.05f}, {0.06f, 0.07f, 0.12f}, kDark);
  if (antenna)
    for (int k = -1; k <= 1; k += 2) {
      Mesh r;
      r.box({0, 0.26f, 0}, {0.016f, 0.26f, 0.016f}, kLight);
      r.ball({0, 0.54f, 0}, {0.04f, 0.04f, 0.04f}, 6, 4, kRed);
      m.add(r, [k](V3 p) { return rot_z(p, float(k) * -0.6f) + V3{0, 0.6f, 0}; });
    }
}

void heart(Mesh& m, float t) {
  static const char* rows[7] = {".##.##.", "#+#####", "#+#####", "#######", ".#####.", "..###..", "...#..."};
  for (int y = 0; y < 7; ++y)
    for (int x = 0; x < 7; ++x) {
      if (rows[y][x] == '.') continue;
      const float z = 0.05f * std::sin(t * 2.4f + float(x + y) * 0.7f);
      m.box({float(x - 3) * 0.23f, float(3 - y) * 0.23f, z}, {0.105f, 0.105f, 0.13f}, rows[y][x] == '+' ? 0xFFB3AC : kRed);
    }
}

// A little boxer made of cubes, guard up. Heads and gloves stick out.
void voxel_boxer(Mesh& m) {
  static const char* rows[12] = {"...hhh...", "...hhh...", "...sss...", ".r.sss.r.", "rrr.s.rrr", ".rsssssr.",
                                 "..sssss..", "...sss...", "...bbb...", "..bbbbb..", "..bb.bb..", "..kk.kk.."};
  constexpr float kStep = 0.145f, kHalf = 0.068f;
  for (int y = 0; y < 12; ++y)
    for (int x = 0; x < 9; ++x) {
      const char c = rows[y][x];
      if (c == '.') continue;
      const uint32_t col = c == 'h' ? kDark : c == 's' ? 0xE0A070 : c == 'r' ? kRed : c == 'b' ? 0x3C6CF0 : kWhite;
      const float px = float(x - 4) * kStep, py = (5.5f - float(y)) * kStep;
      const int deep = c == 'r' ? 3 : (x >= 3 && x <= 5) || c == 'k' ? 2 : 1;
      for (int z = -1; z < deep; ++z) m.box({px, py, float(z) * kStep}, {kHalf, kHalf, kHalf}, col);
    }
}

void frame(Mesh& m) {
  const float w = 0.84f, h = 0.7f, b = 0.13f;
  auto side = [&](V3 a, V3 e, V3 c, V3 d) { m.quad(a, e, c, d, kWood); };
  // Four sloping mouldings.
  const V3 o[4] = {{-w, -h, 0}, {w, -h, 0}, {w, h, 0}, {-w, h, 0}};
  const V3 r[4] = {{-w + b * 0.5f, -h + b * 0.5f, 0.12f}, {w - b * 0.5f, -h + b * 0.5f, 0.12f}, {w - b * 0.5f, h - b * 0.5f, 0.12f}, {-w + b * 0.5f, h - b * 0.5f, 0.12f}};
  const V3 i[4] = {{-w + b, -h + b, 0.03f}, {w - b, -h + b, 0.03f}, {w - b, h - b, 0.03f}, {-w + b, h - b, 0.03f}};
  for (int k = 0; k < 4; ++k) {
    const int n = (k + 1) % 4;
    side(o[k], o[n], r[n], r[k]);
    m.quad(r[k], r[n], i[n], i[k], kGold);
  }
  m.box({0, 0, -0.03f}, {w, h, 0.03f}, 0x5A3420);
  picture(m, w - b, h - b, 0.02f);
}

void stopwatch(Mesh& m, float t) {
  m.slab(disc(0.66f, 14), -0.12f, 0.1f, kGold, 0xC08A00);
  m.slab(disc(0.55f, 14), 0.1f, 0.12f, kWhite, kGrey);
  for (int i = 0; i < 12; ++i) {
    Mesh k;
    k.box({0, 0.47f, 0.125f}, {0.015f, i % 3 ? 0.03f : 0.055f, 0.008f}, kDark);
    m.add(k, [i](V3 p) { return rot_z(p, float(i) * kPi / 6); });
  }
  Mesh hand;
  hand.slab({{-0.035f, -0.12f}, {0.035f, -0.12f}, {0, 0.44f}}, 0.135f, 0.16f, kRed, kRed);
  m.add(hand, [t](V3 p) { return rot_z(p, -t * 2.2f); });
  m.slab(disc(0.06f, 7), 0.13f, 0.18f, kDark, kDark);
  m.box({0, 0.74f, 0}, {0.07f, 0.09f, 0.06f}, 0xC08A00);
  m.box({0, 0.86f, 0}, {0.14f, 0.05f, 0.09f}, kRed);
  Mesh side;
  side.box({0, 0.74f, 0}, {0.05f, 0.07f, 0.05f}, 0xC08A00);
  m.add(side, [](V3 p) { return rot_z(p, -0.7f); });
}

void torn_tv(Mesh& m, float t) {
  m.slab(plate(0.92f, 0.6f, 0.03f), -0.06f, 0.0f, kDark, kDark);
  Mesh p;
  picture(p, 0.72f, 0.52f, 0.0f);
  // The lower half lags behind the upper one.
  const float gap = 0.13f * std::sin(t * 2);
  m.add(p, [gap](V3 q) { return V3{q.x + (q.y > 0.129f ? gap : 0), q.y, q.z}; });
  m.box({0, 0.13f, 0.09f}, {0.88f, 0.012f, 0.01f}, kGold);
  m.box({0, -0.72f, -0.03f}, {0.07f, 0.1f, 0.04f}, kDark);
  m.box({0, -0.83f, 0}, {0.36f, 0.025f, 0.18f}, kDark);
}

void big_tv(Mesh& m, float t) {
  flat_tv(m, 0.62f, 0.38f, false);
  const float out = 0.05f * std::sin(t * 3);
  for (int sx = -1; sx <= 1; sx += 2)
    for (int sy = -1; sy <= 1; sy += 2) {
      Mesh a;
      a.slab({{0.22f, 0.22f}, {0.02f, 0.22f}, {0.09f, 0.15f}, {-0.04f, 0.02f}, {0.02f, -0.04f}, {0.15f, 0.09f}, {0.22f, 0.02f}}, -0.04f, 0.04f, kGold, 0xC08A00);
      m.add(a, [=](V3 p) { return V3{float(sx) * (p.x + 0.7f + out), float(sy) * (p.y + 0.46f + out), p.z}; });
    }
}

void gamepad(Mesh& m, bool lit, float t) {
  const uint32_t body = 0x3A4054, edge = 0x262A38;
  m.slab({{-0.5f, 0.42f}, {-0.75f, 0.34f}, {-0.9f, 0.02f}, {-0.98f, -0.4f}, {-0.86f, -0.56f}, {-0.68f, -0.5f}, {-0.42f, -0.2f},
          {0.42f, -0.2f}, {0.68f, -0.5f}, {0.86f, -0.56f}, {0.98f, -0.4f}, {0.9f, 0.02f}, {0.75f, 0.34f}, {0.5f, 0.42f}},
         -0.14f, 0.14f, body, edge);
  m.box({-0.6f, 0.4f, -0.04f}, {0.17f, 0.06f, 0.08f}, kGrey);               // shoulders
  m.box({0.6f, 0.4f, -0.04f}, {0.17f, 0.06f, 0.08f}, kGrey);
  auto stick = [&](float x, float y) {
    Mesh s;
    s.lathe({{0.15f, 0.14f}, {0.15f, 0.17f}, {0.06f, 0.18f}, {0.06f, 0.26f}, {0.13f, 0.28f}, {0.13f, 0.33f}, {0, 0.31f}}, 8, 0x1A1E2A);
    m.add(s, [=](V3 p) {
      const V3 q = rot_x(p, kPi / 2);
      const float lean = (q.z - 0.18f) * 0.35f;
      return V3{q.x + x + (q.z > 0.2f ? lean * std::cos(t * 2) : 0), q.y + y + (q.z > 0.2f ? lean * std::sin(t * 2) : 0), q.z};
    });
  };
  stick(-0.6f, 0.12f);
  stick(0.27f, -0.06f);
  m.box({-0.27f, -0.06f, 0.16f}, {0.13f, 0.042f, 0.03f}, kLight);           // D-pad
  m.box({-0.27f, -0.06f, 0.16f}, {0.042f, 0.13f, 0.03f}, kLight);
  const struct { float x, y; uint32_t c; bool punch; } b[4] = {
      {0.6f, 0.26f, 0xE8B820, false}, {0.6f, -0.02f, 0x3FB45E, true}, {0.46f, 0.12f, 0x3C7BE8, true}, {0.74f, 0.12f, 0xD8362E, false}};
  for (int i = 0; i < 4; ++i) {
    // With the punch buttons lit, they take turns going down.
    const bool on = !lit || b[i].punch;
    const float down = lit && b[i].punch && std::sin(t * 5 + (i == 1 ? 0 : kPi)) > 0.3f ? 0.05f : 0;
    m.slab(disc(0.075f, 8, b[i].x, b[i].y), 0.14f, 0.22f - down, on ? b[i].c : 0x565C70, on ? b[i].c : 0x565C70);
  }
  m.box({-0.08f, 0.16f, 0.15f}, {0.045f, 0.022f, 0.015f}, kGrey);
  m.box({0.08f, 0.16f, 0.15f}, {0.045f, 0.022f, 0.015f}, kGrey);
}

void bolt(Mesh& m) {
  m.slab({{0.1f, 0.92f}, {-0.46f, -0.08f}, {-0.08f, -0.08f}, {-0.2f, -0.92f}, {0.46f, 0.2f}, {0.06f, 0.2f}, {0.36f, 0.92f}},
         -0.13f, 0.13f, kGold, 0xE07B10);
}

void bell(Mesh& m, float t) {
  Mesh b;
  b.lathe({{0, 0.62f}, {0.22f, 0.58f}, {0.36f, 0.36f}, {0.42f, -0.1f}, {0.6f, -0.42f}, {0.66f, -0.5f}, {0.58f, -0.5f}, {0, -0.3f}}, 11, kGold);
  b.lathe({{0.62f, -0.41f}, {0.68f, -0.5f}, {0.6f, -0.53f}}, 11, 0xC08A00);
  b.ball({0, 0.7f, 0}, {0.11f, 0.11f, 0.11f}, 7, 5, 0xC08A00);
  const float a = 0.3f * std::sin(t * 4);
  m.add(b, [a](V3 p) { return rot_z(p - V3{0, 0.7f, 0}, a) + V3{0, 0.7f, 0}; });
  Mesh c;
  c.ball({0, -0.56f, 0}, {0.14f, 0.14f, 0.14f}, 7, 5, kRed);
  m.add(c, [a](V3 p) { return rot_z(p - V3{0, 0.7f, 0}, a * 0.4f) + V3{0, 0.7f, 0}; });
}

void door(Mesh& m, float t) {
  m.box({-0.5f, 0, 0}, {0.07f, 0.92f, 0.1f}, kWhite);
  m.box({0.5f, 0, 0}, {0.07f, 0.92f, 0.1f}, kWhite);
  m.box({0, 0.92f, 0}, {0.57f, 0.07f, 0.1f}, kWhite);
  m.box({0, -0.94f, 0.12f}, {0.6f, 0.03f, 0.3f}, 0x7A3B2C);                 // door mat
  m.box({0, 0, -0.08f}, {0.43f, 0.86f, 0.01f}, 0xF6D77A);                   // light inside
  Mesh d;
  d.box({0.42f, -0.02f, 0}, {0.42f, 0.86f, 0.035f}, kRed);
  for (int i = 0; i < 2; ++i) d.box({0.42f, 0.42f - 0.82f * float(i), 0.04f}, {0.28f, 0.3f, 0.012f}, 0xA82019);
  d.box({0.42f, 0.52f, 0.06f}, {0.09f, 0.05f, 0.01f}, kGold);               // number plate
  d.ball({0.75f, -0.04f, 0.09f}, {0.055f, 0.055f, 0.055f}, 6, 4, kGold);
  const float open = 0.55f + 0.3f * std::sin(t * 1.3f);
  m.add(d, [open](V3 p) { return rot_y(p, -open) + V3{-0.43f, 0, 0.05f}; });
}

Mesh build(Model m, float t) {
  Mesh o;
  switch (m) {
    case Model::Glove: glove(o, kRed); break;
    case Model::TwoGloves: {
      // Two players touching gloves.
      const float gap = 0.06f + 0.16f * std::max(0.0f, std::sin(t * 2.6f));
      for (int k = 0; k < 2; ++k) {
        Mesh g;
        glove(g, k ? kGreen : kRed);
        const float s = k ? 1.0f : -1.0f;
        o.add(g, [=](V3 p) {
          V3 q = rot_z(V3{p.x * -s, p.y, p.z}, s * 1.15f) * 0.54f;
          return q + V3{s * (0.48f + gap * 0.8f), 0, 0};
        });
      }
      break;
    }
    case Model::Globe: globe(o, t); break;
    case Model::Cartridge: cartridge(o, false); break;
    case Model::GoldCartridge: cartridge(o, true); break;
    case Model::Gear: gear(o, t); break;
    case Model::Chip: chip(o); break;
    case Model::WideTv: flat_tv(o, 0.95f, 0.46f, true); break;
    case Model::PixelHeart: heart(o, t); break;
    case Model::CrtTv: tube_tv(o, 0x565C70, false, true, 1); break;
    case Model::Frame: frame(o); break;
    case Model::Stopwatch: stopwatch(o, t); break;
    case Model::TornTv: torn_tv(o, t); break;
    case Model::BigTv: big_tv(o, t); break;
    case Model::OldTv: tube_tv(o, kWood, true, false, 0.86f); break;
    case Model::PunchPad: gamepad(o, true, 0.0f + t); break;
    case Model::Pad: gamepad(o, false, t); break;
    case Model::Bolt: bolt(o); break;
    case Model::Bell: bell(o, t); break;
    case Model::Door: door(o, t); break;
    case Model::VoxelBoxer: voxel_boxer(o); break;
    default: break;
  }
  return o;
}
}  // namespace

// Draws at twice the size into a depth-tested buffer, then halves it for
// smooth edges.
void ModelView::render(int n, float t, float zoom) {
  const int big = n * 2;
  color_.assign(size_t(big) * size_t(big), 0);
  depth_.assign(size_t(big) * size_t(big), -1e9f);
  const Mesh mesh = build(model_, t);
  const float yaw = 0.55f * std::sin(t * 0.9f), pitch = 0.22f + 0.06f * std::sin(t * 0.7f);
  const float bob = 0.03f * std::sin(t * 1.7f);
  const V3 light = unit({-0.4f, 0.55f, 0.85f});
  const float cam = 4.2f, k = float(big) * 0.5f * 0.8f * zoom;
  for (const Tri& tri : mesh.tris) {
    V3 p[3];
    for (int i = 0; i < 3; ++i) p[i] = rot_x(rot_y(tri.p[i], yaw), pitch) + V3{0, bob, 0};
    V3 normal = unit(cross(p[1] - p[0], p[2] - p[0]));
    const V3 view = unit(V3{0, 0, cam} - p[0]);
    if (dot(normal, view) < 0) normal = normal * -1;
    const V3 half = unit(light + view);
    const float lit = 0.46f + 0.64f * std::max(0.0f, dot(normal, light));
    const float shine = 0.22f * std::pow(std::max(0.0f, dot(normal, half)), 24.0f);
    uint32_t c = 0xFF000000;
    for (int s = 0; s < 24; s += 8)
      c |= uint32_t(std::clamp((float((tri.color >> s) & 255) / 255 * lit + shine) * 255, 0.0f, 255.0f)) << s;

    float sx[3], sy[3], sz[3];
    for (int i = 0; i < 3; ++i) {
      const float w = cam / (cam - p[i].z);
      sx[i] = float(big) / 2 + p[i].x * w * k;
      sy[i] = float(big) / 2 - p[i].y * w * k;
      sz[i] = w;  // 1/distance, which is linear across the screen
    }
    const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (std::abs(area) < 1e-4f) continue;
    const int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]})))), x1 = std::min(big - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
    const int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]})))), y1 = std::min(big - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        const float px = float(x) + 0.5f, py = float(y) + 0.5f;
        const float b1 = ((px - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (py - sy[0])) / area;
        const float b2 = ((sx[1] - sx[0]) * (py - sy[0]) - (px - sx[0]) * (sy[1] - sy[0])) / area;
        if (b1 < 0 || b2 < 0 || b1 + b2 > 1) continue;
        const float z = sz[0] + b1 * (sz[1] - sz[0]) + b2 * (sz[2] - sz[0]);
        const size_t at = size_t(y) * size_t(big) + size_t(x);
        if (z <= depth_[at]) continue;
        depth_[at] = z;
        color_[at] = c;
      }
  }
  small_.resize(size_t(n) * size_t(n));
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const uint32_t* q = &color_[size_t(y * 2) * size_t(big) + size_t(x * 2)];
      const uint32_t s[4] = {q[0], q[1], q[big], q[big + 1]};
      uint32_t out = 0;
      // Empty pixels are 0, so this is already premultiplied.
      for (int sh = 0; sh < 32; sh += 8) {
        uint32_t sum = 0;
        for (uint32_t v : s) sum += (v >> sh) & 255;
        out |= (sum / 4) << sh;
      }
      small_[size_t(y) * size_t(n) + size_t(x)] = out;
    }
}

void ModelView::draw(Model m, float x, float y, float size, float scale) {
  const Uint64 now = SDL_GetTicks();
  const int n = std::clamp(int(size * scale), 16, 440);  // drawn larger, it's stretched
  const bool changed = m != model_ || n != tex_n_;
  if (m != model_) { model_ = m; since_ = now; }
  if (m == Model::None) return;
  if (changed || now - drawn_ >= 15) {
    drawn_ = now;
    const float age = float(now - since_) / 1000;
    // Pops in slightly too big, then settles.
    const float in = std::min(1.0f, age / 0.22f);
    render(n, age, 0.6f + 0.4f * in + 0.25f * std::sin(in * kPi) * in);
    if (!tex_ || n != tex_n_) {
      if (tex_) SDL_DestroyTexture(tex_);
      tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, n, n);
      SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
      tex_n_ = n;
    }
    SDL_UpdateTexture(tex_, nullptr, small_.data(), n * 4);
  }
  SDL_SetTextureColorMod(tex_, 135, 135, 145);  // dimmed: it's behind text
  const SDL_FRect dst{x, y, size, size};
  SDL_RenderTexture(ren_, tex_, nullptr, &dst);
}

}  // namespace apo
