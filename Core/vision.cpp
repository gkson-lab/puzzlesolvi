#include "vision.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace vision {
extern const unsigned char kSeed[];
extern const unsigned int kSeedLen;

namespace {
struct RGB { float r, g, b; };
float lum(const RGB &c) { return .299f * c.r + .587f * c.g + .114f * c.b; }
float dist(const RGB &a, const RGB &b) {
  float x = a.r - b.r, y = a.g - b.g, z = a.b - b.b;
  return std::sqrt(x * x + y * y + z * z);
}
RGB at(const Image &im, float x, float y) {
  int xi = std::clamp(int(x), 0, im.w - 1), yi = std::clamp(int(y), 0, im.h - 1);
  const uint8_t *p = im.px + yi * im.stride + xi * 4;
  return {float(p[0]), float(p[1]), float(p[2])};
}
float median(std::vector<float> &v) {
  std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
  return v[v.size() / 2];
}

// share of near-corner samples that fit a two-tone checkerboard
float score(const Image &im, float x, float y, float size, float inset, bool quick) {
  float s = size / 8;
  std::vector<float> v[2];
  v[0].reserve(128); v[1].reserve(128);
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++) {
      auto add = [&](float fx, float fy) { v[(r + c) & 1].push_back(lum(at(im, x + (c + fx) * s, y + (r + fy) * s))); };
      add(1 - inset, inset);
      add(inset, 1 - inset);
      if (!quick) { add(inset, inset); add(1 - inset, 1 - inset); }
    }
  std::vector<float> a = v[0], b = v[1];
  float ma = median(a), mb = median(b), d = ma - mb;   // a8 / h1 corners are always light
  if (d < 14) return 0;
  float tol = std::max(8.f, d * .3f);
  int ok = 0;
  for (float q : v[0]) ok += std::fabs(q - ma) < tol;
  for (float q : v[1]) ok += std::fabs(q - mb) < tol;
  return float(ok) / float(v[0].size() + v[1].size());
}
float fine(const Image &im, float x, float y, float size) {
  return score(im, x, y, size, .04f, false) + score(im, x, y, size, .1f, false);
}

// corner cells hold printed coordinates, so they never count
bool corner(int r, int c) {
  int a = std::min(r, N - 1 - r), b = std::min(c, N - 1 - c);
  return a < 5 && b < 4;
}

Feature feature(const Image &im, const Board &b, int row, int col, RGB &bg) {
  float s = b.size / 8, x0 = b.x + col * s, y0 = b.y + row * s;
  // own background: the most agreed-on of the edge samples, so highlights don't matter
  RGB e[8]; int n = 0;
  for (float q : {.05f, .95f})
    for (float p : {.05f, .95f}) { e[n++] = at(im, x0 + p * s, y0 + q * s); }
  for (float q : {.3f, .7f}) { e[n++] = at(im, x0 + .04f * s, y0 + q * s); e[n++] = at(im, x0 + .96f * s, y0 + q * s); }
  float best = 1e9;
  for (int i = 0; i < 8; i++) {
    float t = 0;
    for (int j = 0; j < 8; j++) t += std::min(60.f, dist(e[i], e[j]));
    if (t < best) { best = t; bg = e[i]; }
  }
  Feature f; float fill = 0; int cells = 0;
  float mm[N * N], ll[N * N]; bool outside = false;
  for (int r = 0; r < N; r++)
    for (int c = 0; c < N; c++) {
      float m = 0, l = 0; int k = 0;
      for (float dy : {.17f, .5f, .83f})
        for (float dx : {.17f, .5f, .83f}) {
          RGB p = at(im, x0 + s * (.05f + .9f * (c + dx) / N), y0 + s * (.05f + .9f * (r + dy) / N));
          m += std::clamp((dist(p, bg) - 14) / 26, 0.f, 1.f); l += lum(p); k++;
        }
      m /= k; l /= k;
      if (corner(r, c)) m = 0; else { fill += m; cells++; }
      mm[r * N + c] = m; ll[r * N + c] = l;
      if (m > .35f && std::max(std::abs(2 * r - N + 1), std::abs(2 * c - N + 1)) > N * .5f) outside = true;
    }
  // thin outlines land differently at every board size, so compare soft shapes
  for (int r = 0; r < N; r++)
    for (int c = 0; c < N; c++) {
      float m = 0, l = 0, w = 0;
      for (int y = std::max(0, r - 1); y <= std::min(N - 1, r + 1); y++)
        for (int x = std::max(0, c - 1); x <= std::min(N - 1, c + 1); x++) { float k = (y == r ? 2 : 1) * (x == c ? 2 : 1), q = mm[y * N + x]; m += k * q; l += k * q * ll[y * N + x]; w += k; }
      f.mask[r * N + c] = uint8_t(m / w * 255); f.lum[r * N + c] = m > 0 ? uint8_t(l / m) : 0;
    }
  f.under = lum(bg);
  f.fill = outside ? fill / cells : 0;     // a legal-move dot never leaves the middle
  return f;
}

float compare(const Feature &a, const Feature &b) {
  float best = 9;
  for (int dy = -1; dy <= 1; dy++)
    for (int dx = -1; dx <= 1; dx++) {
      float num = 0, den = 1;
      for (int r = 1; r < N - 1; r++)
        for (int c = 1; c < N - 1; c++) {
          int i = r * N + c, j = (r + dy) * N + c + dx;
          float p = a.mask[i] / 255.f, q = b.mask[j] / 255.f;
          num += std::fabs(p - q) + std::min(p, q) * std::min(1.f, std::fabs(float(a.lum[i]) - b.lum[j]) / 110.f);
          den += std::max(p, q);
        }
      best = std::min(best, num / den);
    }
  return best;
}
float inkLum(const Feature &f) {
  float a = 0, b = 1e-3f;
  for (int i = 0; i < N * N; i++) { a += f.mask[i] * float(f.lum[i]); b += f.mask[i]; }
  return a / b;
}
const char *kBack = "rnbqkbnr";

// a piece as a filled outline, so sets drawn in different styles can be compared
struct Shape { std::array<float, N * N> in; float lum = 0; int top = N, bottom = -1, left = N, right = -1; };
Shape outline(const Feature &f) {
  Shape s; std::array<uint8_t, N * N> out{}; std::vector<int> todo;
  auto visit = [&](int r, int c) { int i = r * N + c; if (r >= 0 && c >= 0 && r < N && c < N && !out[i] && f.mask[i] < 80) { out[i] = 1; todo.push_back(i); } };
  for (int k = 0; k < N; k++) { visit(0, k); visit(N - 1, k); visit(k, 0); visit(k, N - 1); }
  while (!todo.empty()) { int i = todo.back(); todo.pop_back(); visit(i / N - 1, i % N); visit(i / N + 1, i % N); visit(i / N, i % N - 1); visit(i / N, i % N + 1); }
  float l = 0; int n = 0;
  for (int i = 0; i < N * N; i++) {
    s.in[i] = out[i] ? f.mask[i] / 255.f : 1; if (out[i]) continue;
    int r = i / N, c = i % N; s.top = std::min(s.top, r); s.bottom = std::max(s.bottom, r); s.left = std::min(s.left, c); s.right = std::max(s.right, c);
    if (r > 0 && c > 0 && r < N - 1 && c < N - 1 && !out[i - 1] && !out[i + 1] && !out[i - N] && !out[i + N]) { float m = f.mask[i] / 255.f; l += f.lum[i] ? f.lum[i] * m + (1 - m) * f.under : f.under; n++; }
  }
  s.lum = n ? l / n : f.under; return s;
}
// every set at one height, pieces standing on the same line, so a pawn stays smaller than a king
Shape level(const Shape &s, float tall) {
  Shape o; o.lum = s.lum; float k = tall / 17, mid = (s.left + s.right) / 2.f;
  for (int r = 0; r < N; r++) for (int c = 0; c < N; c++) {
    float y = s.bottom - (N - 2 - r) * k, x = mid + (c - (N - 1) / 2.f) * k; int yi = int(std::floor(y)), xi = int(std::floor(x)); float v = 0;
    for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) if (yi + a >= 0 && yi + a < N && xi + b >= 0 && xi + b < N) v += s.in[(yi + a) * N + xi + b] * (a ? y - yi : 1 - y + yi) * (b ? x - xi : 1 - x + xi);
    o.in[r * N + c] = v;
  }
  return o;
}
float apart(const Shape &a, const Shape &b) {
  float best = 9;
  for (int dx = -1; dx <= 1; dx++) {
    float num = 0, den = 1;
    for (int r = 0; r < N; r++) for (int c = 1; c < N - 1; c++) { float p = a.in[r * N + c], q = b.in[r * N + c + dx]; num += std::fabs(p - q); den += std::max(p, q); }
    best = std::min(best, num / den);
  }
  return best;
}
float tallest(const std::vector<Shape> &v) { float t = 1; for (auto &s : v) t = std::max(t, float(s.bottom - s.top + 1)); return t; }

// every place and size on a big screen. each level halves the picture, so boards are always 160 to 320 px in the search
Board sweep(const Image &im) {
  int w = im.w, h = im.h; float scale = 1;
  std::vector<uint8_t> g(size_t(w) * h);
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
    const uint8_t *p = im.px + size_t(y) * im.stride + x * 4; g[size_t(y) * w + x] = uint8_t((p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8);
  }
  Board best; float top = .74f;
  for (;;) {
    for (float S = scale == 1 ? 200.f : 160.f; S < 326 && S <= std::min(w, h); S *= 1.015f) {
      // pairs of neighbours, light then dark, spread over the board. nearly every place fails in the first few
      static const int at[14][2] = {{0,0},{7,7},{3,3},{0,6},{6,0},{4,2},{2,4},{7,1},{1,7},{5,5},{2,0},{4,6},{1,3},{6,4}};
      int off[14][4]; float s = S / 8;
      for (int i = 0; i < 14; i++) {
        int r = at[i][0], c = at[i][1], d = c == 7 ? -1 : 1;
        auto o = [&](float cc, float rr) { return int(rr * s) * w + int(cc * s); };
        off[i][0] = o(c + .91f, r + .09f); off[i][1] = o(c + d + .91f, r + .09f);
        off[i][2] = o(c + .09f, r + .91f); off[i][3] = o(c + d + .09f, r + .91f);
      }
      int step = std::max(1, int(S * .011f));
      for (int y = 0; y + S < h; y += step) for (int x = 0; x + S < w; x += step) {
        const uint8_t *p = g.data() + size_t(y) * w + x; int bad = 0;
        for (int i = 0; i < 14 && bad < 6; i++) bad += (p[off[i][0]] - p[off[i][1]] < 12) + (p[off[i][2]] - p[off[i][3]] < 12);
        if (bad >= 6) continue;
        float q = score(im, x * scale, y * scale, S * scale, .09f, true);
        if (q > .74f) q += .1f * score(im, x * scale, y * scale, S * scale, .04f, false);
        if (q > top) { top = q; best = {x * scale, y * scale, S * scale, true}; }
      }
    }
    if (std::min(w, h) < 326) break;
    int W = w / 2, H = h / 2; std::vector<uint8_t> n(size_t(W) * H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
      const uint8_t *p = g.data() + size_t(2 * y) * w + 2 * x; n[size_t(y) * W + x] = uint8_t((p[0] + p[1] + p[w] + p[w + 1]) / 4);
    }
    g.swap(n); w = W; h = H; scale *= 2;
  }
  return best;
}
// sit exactly on the lines between the squares. corners alone leave a few pixels of doubt
void snap(const Image &im, Board &b) {
  float s = b.size / 8, reach = std::max(2.f, s * .06f), at0[2], step[2];
  for (int axis = 0; axis < 2; axis++) {
    float o = axis ? b.y : b.x, other = axis ? b.x : b.y; double n = 0, k1 = 0, k2 = 0, p1 = 0, kp = 0;
    for (int k = 1; k < 8; k++) {
      std::vector<float> found;
      for (int q = 0; q < 8; q++) for (float in : {.07f, .13f, .87f, .93f}) {
        float line = o + k * s, along = other + (q + in) * s, best = 9; int where = 0; float sign = ((k + q) & 1) ? 1 : -1;
        for (int d = -int(reach) - 1; d <= int(reach) + 1; d++) {
          auto l = [&](float t) { return lum(axis ? at(im, along, std::floor(line) + t) : at(im, std::floor(line) + t, along)); };
          float jump = sign * (l(d - 1) - l(d)) ; if (jump > best) { best = jump; where = d; }
        }
        if (best > 9) found.push_back(std::floor(line) + where);
      }
      if (found.size() < 8) continue;
      float m = median(found); int agree = 0; for (float v : found) agree += std::fabs(v - m) < 1.1f; if (agree * 10 < int(found.size()) * 6) continue;
      n++; k1 += k; k2 += k * k; p1 += m; kp += k * m;
    }
    double det = n * k2 - k1 * k1; if (n < 4 || det < 1) return;
    step[axis] = float((n * kp - k1 * p1) / det); at0[axis] = float((p1 - step[axis] * k1) / n);
  }
  if (std::fabs(step[0] - step[1]) > s * .02f || std::fabs(step[0] - s) > s * .03f || std::fabs(at0[0] - b.x) > s * .12f || std::fabs(at0[1] - b.y) > s * .12f) return;
  b.x = at0[0]; b.y = at0[1]; b.size = (step[0] + step[1]) * 4;
}
}  // namespace

Board findBoard(const Image &im, const Board &hint, bool anywhere) {
  if (hint.ok && fine(im, hint.x, hint.y, hint.size) > 1.5f) return hint;
  Board best; float top = .74f;
  float W = float(im.w);
  auto scan = [&](float x, float S) {
    for (float y = 0; y + S <= im.h; y += 3) {
      float q = score(im, x, y, S, .09f, true);
      if (q > top) { top = q; best = {x, y, S, true}; }
    }
  };
  if (anywhere) best = sweep(im);
  else for (float S = W; S >= W * .55f; S -= 5) {
    scan((W - S) / 2, S);
    if (W - S > 8) { scan(0, S); scan(W - S, S); }
  }
  if (!best.ok) return best;
  float f = fine(im, best.x, best.y, best.size);
  for (float step : {std::max(3.f, best.size / 200), 1.5f, .75f, .5f})
    for (int pass = 0; pass < 4; pass++) {
      Board from = best; bool moved = false;
      for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) for (int ds = -1; ds <= 1; ds++) {
        Board t = {from.x + dx * step, from.y + dy * step, from.size + ds * step, true};
        if (t.x < -1 || t.y < 0 || t.x + t.size > W + 1 || t.y + t.size > im.h) continue;
        float q = fine(im, t.x, t.y, t.size);
        if (q > f + 1e-4f) { f = q; best = t; moved = true; }
      }
      if (!moved) break;
    }
  // sit in the middle of the plateau
  auto slack = [&](float dx, float dy) { float k = 0; while (k < 8 && fine(im, best.x + dx * (k + .5f), best.y + dy * (k + .5f), best.size) >= f - .02f) k += .5f; return k; };
  best.x += (slack(1, 0) - slack(-1, 0)) / 2;
  best.y += (slack(0, 1) - slack(0, -1)) / 2;
  best.ok = f > 1.55f;
  if (best.ok) snap(im, best);
  return best;
}

// the printed rank numbers: a 1 has far less ink than an 8, wherever the site puts them
static int numbers(const Image &im, const Board &b, const std::array<RGB, 64> &bg) {
  float s = b.size / 8;
  for (float x0 : {.015f, 7.8f}) {
    float ink[8];
    for (int r = 0; r < 8; r++) {
      RGB here = bg[r * 8 + (x0 > 1 ? 7 : 0)], other = bg[r * 8 + (x0 > 1 ? 6 : 1)]; float span = std::max(20.f, std::fabs(lum(here) - lum(other))); ink[r] = 0;
      for (int i = 0; i < 24; i++) for (int j = 0; j < 20; j++) ink[r] += std::min(1.f, std::fabs(lum(at(im, b.x + (x0 + .185f * (j + .5f) / 20) * s, b.y + (r + .015f + .235f * (i + .5f) / 24) * s)) - lum(here)) / span) / 480;
    }
    float least = 9; int k = 0; for (int r = 0; r < 8; r++) if (ink[r] < least) { least = ink[r]; k = r; }
    if (least < .03f || (k != 0 && k != 7)) continue;
    if (ink[7 - k] > least * 1.3f && ink[7 - k] < .7f) return k == 7;
  }
  return -1;
}

// pieces of a set nobody has shown it: names them by outline, helped by what a chess position must look like
static bool guess(const std::array<Feature, 64> &f, const std::array<bool, 64> &full, const std::vector<PieceSet> &sets, std::array<char, 64> &cells) {
  static const char types[] = "kqrbnp";
  static size_t known = 0; static std::vector<std::pair<int, Shape>> refs;
  if (known != sets.size()) {
    known = sets.size(); refs.clear();
    for (auto &set : sets) { std::vector<Shape> v; for (auto &q : set) v.push_back(outline(q.f)); float t = tallest(v); for (size_t i = 0; i < v.size(); i++) refs.push_back({int(strchr(types, set[i].piece | 32) - types), level(v[i], t)}); }
  }
  std::vector<int> at; std::vector<Shape> v;
  for (int i = 0; i < 64; i++) if (full[i]) { at.push_back(i); v.push_back(outline(f[i])); }
  size_t n = v.size(); if (n < 3 || n > 32) return false;
  float t = tallest(v); for (auto &s : v) s = level(s, t);
  // the two colours are the two ends of the biggest jump in brightness
  std::vector<float> l; for (auto &s : v) l.push_back(s.lum); std::sort(l.begin(), l.end());
  float gap = 0, cut = 0; for (size_t i = 1; i < n; i++) if (l[i] - l[i - 1] > gap) { gap = l[i] - l[i - 1]; cut = (l[i] + l[i - 1]) / 2; }
  if (gap < 18) return false;
  std::vector<std::array<float, 6>> own(n), cost(n);
  for (size_t i = 0; i < n; i++) { own[i].fill(9); for (auto &r : refs) own[i][r.first] = std::min(own[i][r.first], apart(v[i], r.second)); }
  // twins on the board must be the same piece, so they vote together
  for (size_t i = 0; i < n; i++) {
    cost[i].fill(0); float w = 0; int many = 0;
    for (size_t j = 0; j < n; j++) if (i == j || apart(v[i], v[j]) < .07f) { w++; many += (v[i].lum > cut) == (v[j].lum > cut); for (int k = 0; k < 6; k++) cost[i][k] += own[j][k]; }
    for (float &c : cost[i]) c /= w;
    if (many > 2) for (int k = 0; k < 5; k++) cost[i][k] += .15f;      // three alike are pawns, whatever they look like
    if (at[i] < 8 || at[i] > 55) cost[i][5] = 9;
  }
  float total = 0;
  for (int white = 0; white < 2; white++) {
    int king = -1; float top = -99;
    for (size_t i = 0; i < n; i++) if ((v[i].lum > cut) == bool(white)) { float edge = *std::min_element(cost[i].begin() + 1, cost[i].end()) - cost[i][0]; if (edge > top) { top = edge; king = int(i); } }
    if (king < 0) return false;
    for (size_t i = 0; i < n; i++) if ((v[i].lum > cut) == bool(white)) {
      int k = int(i) == king ? 0 : int(std::min_element(cost[i].begin() + 1, cost[i].end()) - cost[i].begin());
      total += std::min(1.f, cost[i][k]); cells[at[i]] = char(types[k] - (white ? 32 : 0));
    }
  }
  return total / n < .3f;
}

Reading Reader::read(const Image &im) {
  Reading out;
  out.cells.fill('.'); out.lit.fill(false);
  out.board = last_ = findBoard(im, last_, anywhere);
  if (!last_.ok) return out;

  std::array<Feature, 64> f; std::array<RGB, 64> bg; std::array<bool, 64> full{};
  for (int i = 0; i < 64; i++) {
    f[i] = feature(im, last_, i / 8, i % 8, bg[i]);
    full[i] = f[i].fill > .1f;
    out.pieces += full[i];
  }
  // a square whose background is off its tone is a highlight
  for (int tone = 0; tone < 2; tone++) {
    std::vector<float> r, g, b;
    for (int i = 0; i < 64; i++) if (((i / 8 + i % 8) & 1) == tone) { r.push_back(bg[i].r); g.push_back(bg[i].g); b.push_back(bg[i].b); }
    RGB m{median(r), median(g), median(b)};
    for (int i = 0; i < 64; i++) if (((i / 8 + i % 8) & 1) == tone) out.lit[i] = dist(bg[i], m) > 26;
  }

  out.whiteBottom = numbers(im, last_, bg);

  // the opening position is recognisable without knowing any piece, and names all of them
  bool shape = true;
  for (int i = 0; i < 64; i++) shape &= full[i] == (i / 8 < 2 || i / 8 > 5);
  if (shape) {
    float up = 0, down = 0;
    for (int i = 0; i < 16; i++) { up += inkLum(f[i]) / 16; down += inkLum(f[48 + i]) / 16; }
    bool same = std::fabs(up - down) > 25;
    for (int c = 1; c < 8 && same; c++) same = compare(f[8 + c], f[8]) < .38f || compare(f[8 + c], f[9]) < .38f;
    for (int row : {0, 56}) for (int c = 0; c < 3 && same; c++) same = compare(f[row + c], f[row + 7 - c]) < .45f;
    if (same) {
      out.start = true; out.startWhiteBottom = down > up;
      PieceSet set;
      for (int i = 0; i < 64; i++) if (full[i]) {
        int r = i / 8, c = i % 8;
        char p = (r == 1 || r == 6) ? 'p' : kBack[out.startWhiteBottom ? c : 7 - c];
        if ((r > 3) == out.startWhiteBottom) p = char(p - 32);
        out.cells[i] = p; set.push_back({p, f[i]});
      }
      float nearest = 9;
      for (auto &s : sets_) {
        float t = 0;
        for (size_t k = 0; k < set.size(); k++) {
          float d = 9;
          for (auto &q : s) if (q.piece == set[k].piece) d = std::min(d, compare(set[k].f, q.f));
          t += d / set.size();
        }
        nearest = std::min(nearest, t);
      }
      if (nearest > .1f) {
        if (sets_.size() >= builtin_ + 8) sets_.erase(sets_.begin() + builtin_);
        sets_.push_back(set); out.learned = true; save();
      }
      out.filled = out.cells; return out;
    }
  }

  float bestTotal = 1e9; size_t best = 0;
  auto match = [&](size_t k) {
    float total = 0; int unknown = 0; std::array<char, 64> cells; cells.fill('.');
    for (int i = 0; i < 64; i++) if (full[i]) {
      float d = 9; char p = '?';
      for (auto &q : sets_[k]) { float t = compare(f[i], q.f); if (t < d) { d = t; p = q.piece; } }
      if (d > .42f) { p = '?'; unknown++; }
      cells[i] = p; total += std::min(d, 1.f);
    }
    if (total < bestTotal) { bestTotal = total; best = k; out.cells = cells; out.unknown = unknown; }
  };
  if (used_ < sets_.size()) match(used_);
  if (out.unknown || bestTotal > .15f * out.pieces) for (size_t k = 0; k < sets_.size(); k++) if (k != used_) match(k);
  used_ = best;
  std::array<char, 64> cells; cells.fill('.');
  out.filled = out.cells;
  if (out.unknown && guess(f, full, sets_, cells)) {
    if (bestTotal > .29f * out.pieces && out.unknown * 4 > out.pieces) { out.filled = cells; out.guessed = true; }
    else for (int i = 0; i < 64; i++) if (out.cells[i] == '?') out.filled[i] = cells[i];
  }
  return out;
}

static std::vector<PieceSet> parse(const unsigned char *d, size_t n) {
  const size_t rec = 1 + 2 * N * N; std::vector<PieceSet> v;
  for (size_t o = 0; o + 32 * rec <= n; o += 32 * rec) {
    PieceSet s(32);
    for (int k = 0; k < 32; k++) {
      const unsigned char *p = d + o + k * rec;
      s[k].piece = char(p[0]);
      memcpy(s[k].f.mask.data(), p + 1, N * N); memcpy(s[k].f.lum.data(), p + 1 + N * N, N * N);
    }
    v.push_back(s);
  }
  return v;
}
void Reader::load(const std::string &path) {
  path_ = path; sets_ = parse(kSeed, kSeedLen); builtin_ = sets_.size();
  if (FILE *fp = fopen(path.c_str(), "rb")) {
    std::vector<unsigned char> d; unsigned char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, fp)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(fp);
    for (auto &s : parse(d.data(), d.size())) sets_.push_back(s);
  }
}
void Reader::save() const {
  if (path_.empty()) return;
  FILE *fp = fopen(path_.c_str(), "wb"); if (!fp) return;
  for (size_t i = builtin_; i < sets_.size(); i++) for (auto &s : sets_[i]) {
    fputc(s.piece, fp); fwrite(s.f.mask.data(), 1, N * N, fp); fwrite(s.f.lum.data(), 1, N * N, fp);
  }
  fclose(fp);
}
void Reader::forget() { sets_.resize(builtin_); used_ = 0; save(); }
}
