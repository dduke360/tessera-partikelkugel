#pragma once
// The drawing engine of the Partikelkugel plugin: five scenes that paint into one RGB565 picture. Free of LVGL and
// ESPHome, so the same code runs in the plugin and in a host test (timing and pictures on a computer).
//
// Scenes: Kugel (the pulsing sphere of 0.2.0, unchanged at the default colours), Lorenz (the Lorenz attractor as a
// trail of line pieces), Harmonograph (a damped Lissajous curve), Formen (points that flow from sphere to torus to
// cube to knot) and Flow field (short-lived particles in a flow, a trail made by darkening the picture).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#ifndef PK_ALLOC
#define PK_ALLOC(n) std::malloc(n)
#define PK_FREE(p) std::free(p)
#endif

namespace pk {

constexpr float TWO_PI = 6.2831853f;
constexpr int MAX_COUNT = 1200;

inline float smooth(float x) { return x * x * (3.f - 2.f * x); }

inline uint32_t &rng_state() {
  static uint32_t s = 2463534242u;
  return s;
}
inline float frand() {  // 0..1
  uint32_t &s = rng_state();
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return (s >> 8) * (1.f / 16777216.f);
}

// hsl (h in degrees, s and l 0..1) -> rgb 0..1
inline void hsl(float h, float s, float l, float &r, float &g, float &b) {
  h = std::fmod(h, 360.f);
  if (h < 0) h += 360.f;
  const float c = (1.f - std::fabs(2.f * l - 1.f)) * s;
  const float hp = h / 60.f;
  const float x = c * (1.f - std::fabs(std::fmod(hp, 2.f) - 1.f));
  float r1 = 0, g1 = 0, b1 = 0;
  if (hp < 1) { r1 = c; g1 = x; }
  else if (hp < 2) { r1 = x; g1 = c; }
  else if (hp < 3) { g1 = c; b1 = x; }
  else if (hp < 4) { g1 = x; b1 = c; }
  else if (hp < 5) { r1 = x; b1 = c; }
  else { r1 = c; b1 = x; }
  const float m = l - c / 2.f;
  r = r1 + m; g = g1 + m; b = b1 + m;
}

inline uint16_t pack565(float r, float g, float b) {
  const int R = std::min(31, std::max(0, (int) std::lround(r * 31.f)));
  const int G = std::min(63, std::max(0, (int) std::lround(g * 63.f)));
  const int B = std::min(31, std::max(0, (int) std::lround(b * 31.f)));
  return (uint16_t) ((R << 11) | (G << 5) | B);
}

// What the person chose for the colours. `anchor` is the hue the scenes' own blue (195 degrees) is moved to; with
// anchor 195, spread, sat and bright 1 every scene keeps its own colours. `dim` is the night factor.
struct Palette {
  float anchor = 195.f, spread = 1.f, sat = 1.f, bright = 1.f, dim = 1.f;
  uint16_t lut[72][8];
  void build() {  // 72 hues x 8 levels, as the scenes with lines and dots use them
    for (int h = 0; h < 72; h++)
      for (int l = 0; l < 8; l++) {
        float r, g, b;
        const float light = std::min(1.f, (28.f + l * 6.f) / 100.f * bright * dim);
        hsl(anchor + (h * 5.f - 195.f) * spread, std::min(1.f, 0.90f * sat), light, r, g, b);
        lut[h][l] = pack565(r, g, b);
      }
  }
  uint16_t col(float hue, int lvl) const {  // `hue`: the scene's own hue; the table already holds the shift
    float own = std::fmod(hue, 360.f);
    if (own < 0) own += 360.f;
    return lut[((int) (own / 5.f)) % 72][std::max(0, std::min(7, lvl))];
  }
};

// The picture: S x S pixels of RGB565 in a w x h buffer (centred), and the box the scene painted, so only that is
// cleared and shown again.
struct Canvas {
  uint16_t *fb = nullptr;
  int w = 0, h = 0, S = 0, ox = 0, oy = 0;
#ifdef PK_STATS
  uint64_t stat_writes = 0, stat_writes_frame = 0;
#endif
  int x0 = 1, y0 = 0, x1 = 0, y1 = -1;      // painted this frame (empty when x1 < x0), glass pixels
  int ox0 = 1, oy0 = 0, ox1 = 0, oy1 = -1;  // painted the frame before

  void setup(uint16_t *buffer, int width, int height) {
    fb = buffer; w = width; h = height; S = std::min(w, h); ox = (w - S) / 2; oy = (h - S) / 2;
  }
  bool empty() const { return x1 < x0; }
  void mark(int xa, int ya, int xb, int yb) {  // a box of the S x S area
    xa += ox; xb += ox; ya += oy; yb += oy;
    if (empty()) { x0 = xa; y0 = ya; x1 = xb; y1 = yb; return; }
    x0 = std::min(x0, xa); y0 = std::min(y0, ya); x1 = std::max(x1, xb); y1 = std::max(y1, yb);
  }
  void mark_all() { x0 = ox; y0 = oy; x1 = ox + S - 1; y1 = oy + S - 1; }
  // Start a frame: forget (or clear) what the last one painted.
  void begin(bool clear) {
    ox0 = x0; oy0 = y0; ox1 = x1; oy1 = y1;
    if (clear && ox1 >= ox0)
      for (int y = oy0; y <= oy1; y++) std::memset(fb + (size_t) y * w + ox0, 0, (size_t) (ox1 - ox0 + 1) * 2);
    x0 = 1; y0 = 0; x1 = 0; y1 = -1;
  }
  // The box to show again: what was and what is. false when nothing.
  bool changed(int &ax, int &ay, int &bx, int &by) const {
    bool any = false;
    auto join = [&](int xa, int ya, int xb, int yb) {
      if (xb < xa) return;
      if (!any) { ax = xa; ay = ya; bx = xb; by = yb; any = true; return; }
      ax = std::min(ax, xa); ay = std::min(ay, ya); bx = std::max(bx, xb); by = std::max(by, yb);
    };
    join(ox0, oy0, ox1, oy1);
    join(x0, y0, x1, y1);
    return any;
  }
  void clear_all() { std::memset(fb, 0, (size_t) w * h * 2); x0 = 1; y0 = 0; x1 = 0; y1 = -1; ox0 = 1; oy0 = 0; ox1 = 0; oy1 = -1; }

  inline void put(int x, int y, uint16_t c) {
    if (x < 0 || y < 0 || x >= S || y >= S) return;
#ifdef PK_STATS
    stat_writes++;
#endif
    fb[(size_t) (y + oy) * w + x + ox] = c;
  }
  void dot(float fx, float fy, uint16_t c, int s) {
    const int x = (int) std::lround(fx) - (s >> 1), y = (int) std::lround(fy) - (s >> 1);
    for (int j = 0; j < s; j++)
      for (int i = 0; i < s; i++) put(x + i, y + j, c);
    mark(std::max(0, x), std::max(0, y), std::min(S - 1, x + s - 1), std::min(S - 1, y + s - 1));
  }
  void line(float fx0, float fy0, float fx1, float fy1, uint16_t c) {  // Bresenham, one pixel wide
    int x0_ = (int) std::lround(fx0), y0_ = (int) std::lround(fy0), x1_ = (int) std::lround(fx1), y1_ = (int) std::lround(fy1);
    if ((x0_ < -400 && x1_ < -400) || (y0_ < -400 && y1_ < -400) || (x0_ > S + 400 && x1_ > S + 400) ||
        (y0_ > S + 400 && y1_ > S + 400))
      return;
    mark(std::max(0, std::min(x0_, x1_)), std::max(0, std::min(y0_, y1_)), std::min(S - 1, std::max(x0_, x1_)),
         std::min(S - 1, std::max(y0_, y1_)));
    const int dx = std::abs(x1_ - x0_), dy = -std::abs(y1_ - y0_), sx = x0_ < x1_ ? 1 : -1, sy = y0_ < y1_ ? 1 : -1;
    int e = dx + dy, n = 0;
    for (;;) {
      put(x0_, y0_, c);
      if ((x0_ == x1_ && y0_ == y1_) || ++n > 900) break;
      const int e2 = 2 * e;
      if (e2 >= dy) { e += dy; x0_ += sx; }
      if (e2 <= dx) { e += dx; y0_ += sy; }
    }
  }
  // Darken the whole picture by a quarter: c - ((c >> 2) & 0x39E7), two pixels in a word where it lines up. The last
  // two bits of every channel are then cleared (& 0xE79C): without that a channel of 1 to 3 never gets below 1 (a
  // quarter of 3 is 0) and the trails leave a faint haze that never goes.
  void decay() {
    for (int y = 0; y < S; y++) {
      uint16_t *p = fb + (size_t) (y + oy) * w + ox;
      int n = S;
      if (((uintptr_t) p & 3) && n > 0) { *p = (uint16_t) ((*p - ((*p >> 2) & 0x39E7)) & 0xE79C); p++; n--; }
      uint32_t *q = reinterpret_cast<uint32_t *>(p);
      for (; n >= 2; n -= 2, q++) *q = (*q - ((*q >> 2) & 0x39E739E7u)) & 0xE79CE79Cu;
      p = reinterpret_cast<uint16_t *>(q);
      if (n) *p = (uint16_t) ((*p - ((*p >> 2) & 0x39E7)) & 0xE79C);
    }
    mark_all();
  }
  // Adds light to one pixel and holds at white (the browser's `lighter`).
  inline void add(int x, int y, int r, int g, int b) {
#ifdef PK_STATS
    stat_writes++;
#endif
    uint16_t *d = fb + (size_t) (y + oy) * w + x + ox;
    const uint16_t v = *d;
    int R = (v >> 11) & 31, G = (v >> 5) & 63, B = v & 31;
    R = std::min(31, R + (r >> 3));
    G = std::min(63, G + (g >> 2));
    B = std::min(31, B + (b >> 3));
    *d = (uint16_t) ((R << 11) | (G << 5) | B);
  }
};

#ifndef PK_BASE
struct PkNoBase {};
#define PK_BASE pk::PkNoBase
#endif

class Scene : public PK_BASE {
 public:
  virtual ~Scene() = default;
  // The time of day in the screen's own zone, for the clock scene; valid false until the screen has its time.
  virtual void set_clock(int, int, bool) {}
  virtual bool init(int count, int S) = 0;
  // t_ms: since this scene began; dt: seconds since the last frame (0 for the first).
  virtual void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float dt) = 0;
  bool clears = true;  // the picture is cleared (the painted box) before each frame
};

// ============================== Kugel: the pulsing sphere of 0.2.0 ==============================
struct KugelParams {
  float cloud = 5.f, form = 2.5f, hold = 7.f, dissolve = 2.f, spin = 0.45f, pulse = 0.10f;
};

class KugelScene : public Scene {
 public:
  explicit KugelScene(const KugelParams &p) : prm_(p) { cycle_ = p.cloud + p.form + p.hold + p.dissolve; }
  ~KugelScene() override { PK_FREE(points_); PK_FREE(seeds_); }

  bool init(int count, int S) override {
    n_ = std::min(MAX_COUNT, std::max(100, count));
    radius_ = 0.32f * S;
    scale_ = radius_ / 200.f;  // the size of a point: the browser's, for a glass whose sphere has a radius of 200
    points_ = static_cast<Point *>(PK_ALLOC(sizeof(Point) * n_));
    seeds_ = static_cast<Seed *>(PK_ALLOC(sizeof(Seed) * n_));
    if (!points_ || !seeds_) { PK_FREE(points_); PK_FREE(seeds_); points_ = nullptr; seeds_ = nullptr; return false; }
    const float golden = TWO_PI / 2.f * (3.f - std::sqrt(5.f));
    for (int i = 0; i < n_; i++) {
      const float y = 1.f - (n_ > 1 ? (float) i / (n_ - 1) : 0.f) * 2.f;
      const float r = std::sqrt(std::max(0.f, 1.f - y * y));
      const float th = golden * i;
      Seed &s = seeds_[i];
      s.sx = std::cos(th) * r; s.sy = y; s.sz = std::sin(th) * r;
      const float ph = frand() * TWO_PI;
      s.s0 = std::sin(ph);        s.c0 = std::cos(ph);
      s.s1 = std::sin(ph * 1.3f); s.c1 = std::cos(ph * 1.3f);
      s.s2 = std::sin(ph * 0.7f); s.c2 = std::cos(ph * 0.7f);
      Point &p = points_[i];
      p.x = (frand() - .5f) * 2.6f; p.y = (frand() - .5f) * 2.6f; p.z = (frand() - .5f) * 2.6f;
      p.vx = p.vy = p.vz = 0.f;
    }
    return true;
  }

  void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float dt) override {
    if (!points_) return;
    const float t = t_ms / 1000.f;
    int steps = (int) std::lround(dt * 60.f);  // the browser's physics step is 1/60 s
    steps = std::min(15, std::max(1, steps));
    for (int s = 0; s < steps; s++) step(t - (float) (steps - 1 - s) / 60.f);
    paint(c, pal, t);
  }

 private:
  struct Point { float x, y, z, vx, vy, vz; };
  struct Seed { float sx, sy, sz; float s0, c0, s1, c1, s2, c2; };

  float k_of(float t) const {  // 0 cloud, 1 sphere
    const float c = cycle_ > 0.f ? std::fmod(t, cycle_) : 0.f;
    if (c < prm_.cloud) return 0.f;
    if (c < prm_.cloud + prm_.form) return smooth((c - prm_.cloud) / prm_.form);
    if (c < prm_.cloud + prm_.form + prm_.hold) return 1.f;
    return 1.f - smooth(std::min(1.f, (c - prm_.cloud - prm_.form - prm_.hold) / prm_.dissolve));
  }

  void step(float ts) {
    const float k = k_of(ts);
    const float pulse = 1.f + prm_.pulse * std::sin(ts * 3.2f) * k;
    const float pull = (0.012f + 0.10f * k) * k;
    const float damp = 0.90f + 0.06f * (1.f - k);
    const float sa = std::sin(ts * 0.7f), ca = std::cos(ts * 0.7f);
    const float sb = std::sin(ts * 0.5f), cb = std::cos(ts * 0.5f);
    const float sc = std::sin(ts * 0.6f), cc = std::cos(ts * 0.6f);
    const float sd = std::sin(ts * 5.f), cd = std::cos(ts * 5.f);
    const bool cloud = k < 0.2f;
    for (int i = 0; i < n_; i++) {
      Point &p = points_[i];
      const Seed &s = seeds_[i];
      p.vx += (sa * s.c0 + ca * s.s0) * 0.0006f;
      p.vy += (cb * s.c1 - sb * s.s1) * 0.0006f;
      p.vz += (sc * s.c2 + cc * s.s2) * 0.0006f;
      const float wob = 1.f + 0.035f * (sd * s.c0 + cd * s.s0) * k;
      const float m = pulse * wob;
      p.vx += (s.sx * m - p.x) * pull;
      p.vy += (s.sy * m - p.y) * pull;
      p.vz += (s.sz * m - p.z) * pull;
      p.vx *= damp; p.vy *= damp; p.vz *= damp;
      p.x += p.vx; p.y += p.vy; p.z += p.vz;
      if (cloud) {
        if (std::fabs(p.x) > 1.5f) p.vx -= (p.x > 0 ? 0.002f : -0.002f);
        if (std::fabs(p.y) > 1.5f) p.vy -= (p.y > 0 ? 0.002f : -0.002f);
        if (std::fabs(p.z) > 1.5f) p.vz -= (p.z > 0 ? 0.002f : -0.002f);
      }
    }
  }

  void paint(Canvas &c, const Palette &pal, float t) {
    const int S = c.S;
    const float k = k_of(t);
    const float rot = t * prm_.spin;
    const float cr = std::cos(rot), sr = std::sin(rot);
    const float beat = 0.2f * k * (0.5f + 0.5f * std::sin(t * 3.2f));
    const float cx = S * 0.5f, cy = S * 0.5f;
    const float gain = pal.bright * pal.dim;
    for (int i = 0; i < n_; i++) {
      const Point &p = points_[i];
      const float rx = p.x * cr + p.z * sr;
      const float rz = std::max(-2.0f, -p.x * sr + p.z * cr);
      const float f = 2.6f / (2.6f + rz);
      const int sx = (int) (cx + rx * radius_ * f);
      const int sy = (int) (cy + p.y * radius_ * f);
      const float depth = std::min(1.f, std::max(0.f, (rz + 1.6f) / 3.2f));  // 0 front (bright), 1 back
      const float glow = std::min(0.9f, std::max(0.f, 0.25f + 0.55f * (1.f - depth) + beat)) * gain;
      if (glow <= 0.01f) continue;
      const float hue = 195.f + 60.f * (p.y * 0.5f + 0.5f) + 25.f * k;
      float r, g, b;
      hsl(pal.anchor + (hue - 195.f) * pal.spread, std::min(1.f, 0.85f * pal.sat), 0.48f + 0.22f * (1.f - depth), r, g, b);
      const int ir = (int) (r * glow * 255.f), ig = (int) (g * glow * 255.f), ib = (int) (b * glow * 255.f);
      const float sz = (1.1f + 1.4f * f) * (1.f + 0.4f * k) * scale_;
      const int s = std::min(4, std::max(2, (int) (sz + 0.5f)));
      const int px = sx - s / 2, py = sy - s / 2;
      if (px < 0 || py < 0 || px + s > S || py + s > S) continue;
      for (int yy = 0; yy < s; yy++)
        for (int xx = 0; xx < s; xx++) c.add(px + xx, py + yy, ir, ig, ib);
      c.mark(px, py, px + s - 1, py + s - 1);
    }
  }

  KugelParams prm_;
  Point *points_ = nullptr;
  Seed *seeds_ = nullptr;
  int n_ = 0;
  float cycle_ = 16.5f, radius_ = 150.f, scale_ = 0.75f;
};

// ============================== Lorenz: the attractor as a trail of line pieces ==============================
class LorenzScene : public Scene {
 public:
  ~LorenzScene() override { PK_FREE(trail_); }
  bool init(int count, int S) override {
    cap_ = std::min(MAX_COUNT, std::max(50, count));
    trail_ = static_cast<float *>(PK_ALLOC(sizeof(float) * 3 * cap_));
    S_ = S;
    return trail_ != nullptr;
  }
  void frame(Canvas &c, const Palette &pal, uint32_t, float dt) override {
    if (!trail_) return;
    int frames = std::min(4, std::max(1, (int) std::lround(dt / 0.04f)));
    for (int f = 0; f < frames; f++) {
      for (int i = 0; i < 2; i++) {
        const float h = 0.011f, dx = 10.f * (y_ - x_), dy = x_ * (28.f - z_) - y_, dz = x_ * y_ - 8.f / 3.f * z_;
        x_ += dx * h; y_ += dy * h; z_ += dz * h;
        push(x_, y_, z_ - 25.f);
      }
      rot_ += 0.006f;
    }
    const float cr = std::cos(rot_), sr = std::sin(rot_), sc = S_ / 56.f;
    float px = 0, py = 0;
    for (int i = 0; i < n_; i++) {
      const float *p = at(i);
      const float x = p[0] * cr + p[1] * sr, z = -p[0] * sr + p[1] * cr, f = 90.f / (90.f + z);
      const float X = S_ / 2.f + x * sc * f, Y = S_ / 2.f - p[2] * sc * f;
      const float u = (float) i / n_;
      if (i) c.line(px, py, X, Y, pal.col(200.f + 90.f * u, (int) (1.f + 6.f * u)));
      px = X; py = Y;
    }
  }

 private:
  void push(float x, float y, float z) {
    float *p = trail_ + 3 * ((head_ + n_) % cap_);
    p[0] = x; p[1] = y; p[2] = z;
    if (n_ < cap_) n_++; else head_ = (head_ + 1) % cap_;
  }
  const float *at(int i) const { return trail_ + 3 * ((head_ + i) % cap_); }
  float *trail_ = nullptr;
  int cap_ = 0, n_ = 0, head_ = 0, S_ = 480;
  float x_ = 0.1f, y_ = 0.f, z_ = 0.f, rot_ = 0.f;
};

// ============================== Harmonograph: a damped Lissajous curve ==============================
class HarmonoScene : public Scene {
 public:
  bool init(int count, int S) override { n_ = std::min(MAX_COUNT, std::max(50, count)); S_ = S; return true; }
  void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float) override {
    const float T = t_ms * 0.00035f, f1 = 2.f + 0.3f * std::sin(T * 0.7f), f2 = 3.f + 0.25f * std::cos(T * 0.5f);
    const float f3 = 3.01f + 0.02f * std::sin(T), f4 = 2.005f + 0.02f * std::cos(T * 1.3f);
    float px = 0, py = 0;
    for (int i = 0; i <= n_; i++) {
      const float u = (float) i / n_ * 26.f, d = std::exp(-u * 0.08f);
      const float x = (std::sin(u * f1 + T * 3.f) + 0.8f * std::sin(u * f3 + 1.3f)) * 0.55f * d;
      const float y = (std::sin(u * f2 + 1.1f) + 0.8f * std::sin(u * f4 + T * 2.f)) * 0.55f * d;
      const float X = S_ / 2.f + x * S_ * 0.46f, Y = S_ / 2.f + y * S_ * 0.46f;
      const float v = (float) i / n_;
      if (i) c.line(px, py, X, Y, pal.col(170.f + 120.f * v, (int) (7.f - 5.f * v)));
      px = X; py = Y;
    }
  }

 private:
  int n_ = 400, S_ = 480;
};

// ============================== Formen: sphere -> torus -> cube -> knot ==============================
class FormenScene : public Scene {
 public:
  ~FormenScene() override { PK_FREE(shapes_); }
  bool init(int count, int S) override {
    m_ = std::min(MAX_COUNT, std::max(50, count));
    S_ = S;
    shapes_ = static_cast<float *>(PK_ALLOC(sizeof(float) * 4 * 3 * m_));
    if (!shapes_) return false;
    const float g = TWO_PI / 2.f * (3.f - std::sqrt(5.f));
    for (int i = 0; i < m_; i++) {
      const float y = 1.f - 2.f * i / (m_ - 1), r = std::sqrt(std::max(0.f, 1.f - y * y)), th = g * i;
      set(0, i, std::cos(th) * r, y, std::sin(th) * r);
      const float v = (float) i / m_ * TWO_PI * 9.f;
      set(1, i, (1.f + 0.42f * std::cos(v)) * std::cos(th) * 0.78f, 0.42f * std::sin(v) * 0.9f,
          (1.f + 0.42f * std::cos(v)) * std::sin(th) * 0.78f);
      const int face = i % 6;
      const float a = std::fmod(i * 0.6180339f, 1.f) * 2.f - 1.f, b = std::fmod(i * 0.7548776f, 1.f) * 2.f - 1.f;
      float cx, cy, cz;
      switch (face) {
        case 0: cx = 1; cy = a; cz = b; break;
        case 1: cx = -1; cy = a; cz = b; break;
        case 2: cx = a; cy = 1; cz = b; break;
        case 3: cx = a; cy = -1; cz = b; break;
        case 4: cx = a; cy = b; cz = 1; break;
        default: cx = a; cy = b; cz = -1; break;
      }
      set(2, i, cx * 0.78f, cy * 0.78f, cz * 0.78f);
      const float t2 = (float) i / m_ * TWO_PI * 3.f;
      set(3, i, (std::sin(t2) + 2.f * std::sin(2.f * t2)) * 0.28f, (std::cos(t2) - 2.f * std::cos(2.f * t2)) * 0.28f,
          -std::sin(3.f * t2) * 0.5f);
    }
    return true;
  }
  void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float) override {
    if (!shapes_) return;
    const float t = (float) t_ms;
    const float HOLD = 3.4f, MOVE = 1.8f, cyc = HOLD + MOVE, ph = std::fmod(t / 1000.f, cyc * 4.f);
    const int idx = (int) (ph / cyc);
    const float local = ph - idx * cyc;
    const float k = local < HOLD ? 0.f : smooth((local - HOLD) / MOVE);
    const float *A = shapes_ + 3 * m_ * idx, *B = shapes_ + 3 * m_ * ((idx + 1) % 4);
    const float rx = t * 0.00031f, ry = t * 0.00047f, cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry);
    const float pulse = 1.f + 0.07f * std::sin(t * 0.0032f);
    for (int i = 0; i < m_; i++) {
      const float *a = A + 3 * i, *b = B + 3 * i;
      const float x = (a[0] + (b[0] - a[0]) * k) * pulse, y = (a[1] + (b[1] - a[1]) * k) * pulse, z = (a[2] + (b[2] - a[2]) * k) * pulse;
      const float y1 = y * cx - z * sx, z1 = y * sx + z * cx, x1 = x * cy + z1 * sy, z2 = -x * sy + z1 * cy;
      const float f = 2.8f / (2.8f + z2), depth = (z2 + 1.5f) / 3.f;
      c.dot(S_ / 2.f + x1 * S_ * 0.30f * f, S_ / 2.f + y1 * S_ * 0.30f * f,
            pal.col(195.f + 70.f * (y1 * 0.5f + 0.5f), (int) (7.f - 6.f * depth)), depth < 0.5f ? 3 : 2);
    }
  }

 private:
  void set(int shape, int i, float x, float y, float z) {
    float *p = shapes_ + 3 * (m_ * shape + i);
    p[0] = x; p[1] = y; p[2] = z;
  }
  float *shapes_ = nullptr;
  int m_ = 400, S_ = 480;
};

// ============================== Flow field: short-lived particles, a trail by darkening ==============================
class FlowScene : public Scene {
 public:
  FlowScene() { clears = false; }
  ~FlowScene() override { PK_FREE(p_); }
  bool init(int count, int S) override {
    n_ = std::min(450, std::max(40, count * 3 / 8));  // 400 -> 150 particles, 1200 -> 450
    S_ = S;
    p_ = static_cast<P *>(PK_ALLOC(sizeof(P) * n_));
    if (!p_) return false;
    for (int i = 0; i < n_; i++) p_[i] = {frand(), frand(), frand() * 200.f};
    return true;
  }
  void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float) override {
    if (!p_) return;
    const float T = t_ms * 0.00018f;
    c.decay();
    for (int i = 0; i < n_; i++) {
      P &p = p_[i];
      const float a = std::sin(p.x * 5.1f + T * 2.f) * 1.7f + std::cos(p.y * 4.3f - T * 1.6f) * 1.7f + std::sin((p.x + p.y) * 3.f + T);
      const float ox = p.x, oy = p.y;
      p.x += std::cos(a) * 0.0045f; p.y += std::sin(a) * 0.0045f; p.age++;
      if (p.x < 0 || p.x > 1 || p.y < 0 || p.y > 1 || p.age > 220) { p.x = frand(); p.y = frand(); p.age = 0; continue; }
      c.line(ox * S_, oy * S_, p.x * S_, p.y * S_, pal.col(185.f + 80.f * (std::fmod(a, 6.283f) / 6.283f + 0.5f), 6));
    }
  }

 private:
  struct P { float x, y, age; };
  P *p_ = nullptr;
  int n_ = 150, S_ = 480;
};

// ============================== Uhr: particles that form the time as 5x7 digits ==============================
class UhrScene : public Scene {
 public:
  ~UhrScene() override { PK_FREE(p_); PK_FREE(cell_); }
  bool init(int count, int S) override {
    n_ = std::min(MAX_COUNT, std::max(100, count));
    S_ = S;
    p_ = static_cast<P *>(PK_ALLOC(sizeof(P) * n_));
    cell_ = static_cast<Cell *>(PK_ALLOC(sizeof(Cell) * MAX_CELLS));
    if (!p_ || !cell_) { PK_FREE(p_); PK_FREE(cell_); p_ = nullptr; cell_ = nullptr; return false; }
    for (int i = 0; i < n_; i++) p_[i] = {frand() * S, frand() * S, 0, 0, 0, 0, false, frand() * TWO_PI};
    return true;
  }
  void set_clock(int hh, int mm, bool valid) override { hh_ = hh; mm_ = mm; valid_ = valid; }

  void frame(Canvas &c, const Palette &pal, uint32_t t_ms, float dt) override {
    if (!p_) return;
    const float cyc = CLOUD + FORM + HOLD + DISS, cc = std::fmod(t_ms / 1000.f, cyc);
    float k;
    if (cc < CLOUD) k = 0.f;
    else if (cc < CLOUD + FORM) k = smooth((cc - CLOUD) / FORM);
    else if (cc < CLOUD + FORM + HOLD) k = 1.f;
    else k = 1.f - smooth((cc - CLOUD - FORM - HOLD) / DISS);
    // A new minute is taken up in the cloud phase of the next round, where nobody sees the particles change places.
    const bool want = valid_ ? (!assigned_valid_ || mm_ != assigned_min_ || hh_ != assigned_hour_) : assigned_valid_;
    if (cc < CLOUD && k == 0.f && want) assign();
    const int frames = std::min(4, std::max(1, (int) std::lround(dt / 0.04f)));
    const float sc = S_ / 480.f;
    for (int f = 0; f < frames; f++) step(t_ms * 0.0006f, k);
    for (int i = 0; i < n_; i++) {
      const P &p = p_[i];
      const float sp = std::min(std::hypot(p.vx, p.vy) / 5.f, 1.f);
      const float hue = 205.f + 40.f * (p.y / S_) + (p.has ? 25.f * k : 0.f);
      c.dot(p.x, p.y, pal.col(hue, (int) (3.f + 4.f * (p.has ? k : sp))), (p.has && k > 0.8f) ? (sc > 0.9f ? 3 : 2) : 2);
    }
  }

 private:
  static constexpr float CLOUD = 4.f, FORM = 2.2f, HOLD = 9.f, DISS = 2.2f;
  static constexpr int MAX_CELLS = 100;
  struct P { float x, y, vx, vy, tx, ty; bool has; float ph; };
  struct Cell { float x, y, size; };

  static const char *glyph(int d, int row) {
    static const char *const F[10][7] = {
        {"01110", "10001", "10011", "10101", "11001", "10001", "01110"}, {"00100", "01100", "00100", "00100", "00100", "00100", "01110"},
        {"01110", "10001", "00001", "00010", "00100", "01000", "11111"}, {"11110", "00001", "00001", "01110", "00001", "00001", "11110"},
        {"00010", "00110", "01010", "10010", "11111", "00010", "00010"}, {"11111", "10000", "11110", "00001", "00001", "10001", "01110"},
        {"00110", "01000", "10000", "11110", "10001", "10001", "01110"}, {"11111", "00001", "00010", "00100", "01000", "01000", "01000"},
        {"01110", "10001", "10001", "01110", "10001", "10001", "01110"}, {"01110", "10001", "10001", "01111", "00001", "00010", "01100"}};
    return F[d][row];
  }

  // The time as cells: hours above, minutes below, two 5x7 digits each, centred.
  void assign() {
    ncell_ = 0;
    const float cs = 21.f * S_ / 480.f, gapRow = 3.f;
    const float totalW = 11.f * cs, totalH = (14.f + gapRow) * cs, ox = (S_ - totalW) / 2.f, oy = (S_ - totalH) / 2.f;
    const int digits[2][2] = {{hh_ / 10, hh_ % 10}, {mm_ / 10, mm_ % 10}};
    if (valid_)
      for (int r = 0; r < 2; r++)
        for (int col = 0; col < 2; col++)
          for (int y = 0; y < 7; y++) {
            const char *g = glyph(digits[r][col], y);
            for (int x = 0; x < 5; x++)
              if (g[x] == '1' && ncell_ < MAX_CELLS)
                cell_[ncell_++] = {ox + (col * 6 + x) * cs + cs / 2.f, oy + (r * (7 + gapRow) + y) * cs + cs / 2.f, cs};
          }
    for (int i = 0; i < n_; i++) p_[i].has = false;
    const int per = ncell_ ? std::max(1, n_ / ncell_) : 0;
    int i = 0;
    for (int ci = 0; ci < ncell_; ci++)
      for (int k = 0; k < per && i < n_; k++, i++) {
        p_[i].has = true;
        p_[i].tx = cell_[ci].x + (frand() - 0.5f) * cell_[ci].size * 0.72f;
        p_[i].ty = cell_[ci].y + (frand() - 0.5f) * cell_[ci].size * 0.72f;
      }
    assigned_valid_ = valid_; assigned_min_ = mm_; assigned_hour_ = hh_;
  }

  void step(float tt, float k) {
    for (int i = 0; i < n_; i++) {
      P &p = p_[i];
      const float a = std::sin(p.x * 0.013f + tt * 1.3f + p.ph) * 2.f + std::cos(p.y * 0.011f - tt) * 2.f;
      p.vx += std::cos(a) * 0.18f; p.vy += std::sin(a) * 0.18f;
      if (p.has) { p.vx += (p.tx - p.x) * 0.075f * k; p.vy += (p.ty - p.y) * 0.075f * k; }
      const float damp = 0.90f + 0.05f * (1.f - k * (p.has ? 1.f : 0.f));
      p.vx *= damp; p.vy *= damp; p.x += p.vx; p.y += p.vy;
      if (p.x < 0) p.x += S_; else if (p.x >= S_) p.x -= S_;
      if (p.y < 0) p.y += S_; else if (p.y >= S_) p.y -= S_;
    }
  }

  P *p_ = nullptr;
  Cell *cell_ = nullptr;
  int n_ = 400, S_ = 480, ncell_ = 0, hh_ = 0, mm_ = 0, assigned_min_ = -1, assigned_hour_ = -1;
  bool valid_ = false, assigned_valid_ = false;
};

// scene ids: 0 Kugel, 1 Lorenz, 2 Harmonograph, 3 Formen, 4 Flow field, 5 Uhr
inline Scene *make_scene(int id, const KugelParams &kp) {
  switch (id) {
    case 1: return new LorenzScene();
    case 2: return new HarmonoScene();
    case 3: return new FormenScene();
    case 4: return new FlowScene();
    case 5: return new UhrScene();
    default: return new KugelScene(kp);
  }
}

}  // namespace pk
