// The achievement medals. Apple's servers held the finished pictures, so the game has only the symbols. The disc and ribbon
// are drawn here to match. Positions are in hundredths of the picture, y down.
#pragma once
#include <math.h>
#include <algorithm>
#include <vector>

struct MedalPixel { float r, g, b, a; };                      // laid out like UnityEngine.Color
enum class Medal { Silver, Gold, LiftOff };                   // completed, perfected, and the first one: gold with smoke

inline std::vector<MedalPixel> draw_medal(Medal kind, int n) {
  struct Rgb { float r, g, b; }; auto mix = [](Rgb a, Rgb b, float t) { return Rgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; };
  constexpr float cx = 50, cy = 43.2f, pi = 3.14159265f; const float px = n / 100.f; const bool gold = kind != Medal::Silver;
  // Each part is lit from the top left and steps down in brightness along the diagonal: {start, before the step, after it, end}.
  static const Rgb face[2][4] = {{{234, 233, 237}, {224, 224, 229}, {203, 203, 209}, {187, 187, 198}}, {{255, 224, 100}, {255, 211, 90}, {255, 197, 76}, {255, 187, 68}}};
  static const Rgb ring[2][4] = {{{191, 190, 195}, {197, 197, 200}, {150, 150, 158}, {144, 143, 154}}, {{251, 180, 45}, {251, 178, 43}, {248, 168, 40}, {251, 160, 35}}};
  static const Rgb rim[2][4] = {{{242, 241, 245}, {234, 233, 237}, {207, 206, 213}, {195, 196, 203}}, {{255, 225, 132}, {255, 215, 103}, {255, 195, 86}, {254, 181, 73}}};
  const Rgb edge = gold ? Rgb{134, 63, 7} : Rgb{140, 140, 143}, pink{244, 8, 88}, wine{116, 7, 72};
  struct Puff { float x, y, r; }; static const Puff puffs[] = {{52.6f, 58, 3.2f}, {55.6f, 61.3f, 3.4f}, {60.4f, 61.2f, 3.4f}, {58.6f, 55.6f, 3.3f}, {65, 59.6f, 2.7f}, {56, 58, 3.6f}, {61, 58.6f, 3.4f}, {63.3f, 52.8f, 1.6f}, {48.4f, 62.4f, 1.1f}, {62.2f, 66.6f, .9f}, {51.6f, 63.6f, .9f}};

  std::vector<MedalPixel> out((size_t)n * n);
  for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
    float x = (i + .5f) / px, y = (j + .5f) / px, d = hypotf(x - cx, y - cy); Rgb c = wine; float a = 0;
    auto cover = [&](float dist) { return std::clamp(.5f - dist * px, 0.f, 1.f); };                                             // of a shape whose edge is `dist` away
    auto put = [&](Rgb v, float k) { if (k <= 0) return; float sum = k + a * (1 - k); c = mix(c, v, k / sum); a = sum; };
    // The ribbon: straight sides and a notch below. Its shadow is the same shape, lower and soft.
    auto ribbon = [&](float yy) { float side = fabsf(x - cx) - 22.9f, bottom = (yy - (84.9f + fabsf(x - cx) * .297f)) * .96f; return std::max({side, bottom, 45 - yy}); };
    put({0, 0, 0}, .36f * std::clamp(.5f - ribbon(y - 1.6f) / 1.6f, 0.f, 1.f));
    float r = ribbon(y); put(wine, cover(r)); put(pink, cover(r + 1.25f));
    // The disc, from its dark edge inwards.
    float t = ((x - cx) + (y - cy)) / (36.4f * sqrtf(2)); auto lit = [&](const Rgb (&v)[4]) { Rgb lo = mix(v[0], v[1], std::clamp(t + 1, 0.f, 1.f)), hi = mix(v[2], v[3], std::clamp(t, 0.f, 1.f)); return mix(lo, hi, std::clamp(.5f + t * (gold ? 1.3f : 36.4f * px), 0.f, 1.f)); };   // gold blends, silver has a sharp shine
    put(edge, cover(d - 36.4f)); put(lit(rim[gold]), cover(d - 35.2f)); put(lit(ring[gold]), cover(d - 30.7f)); put(lit(face[gold]), cover(d - 27.9f));
    if (kind == Medal::LiftOff) {                             // flames below the three engines, then smoke in front of them
      for (auto [fx, fy] : {std::pair{46.4f, 57.2f}, {52.3f, 54.f}, {57.8f, 51.6f}}) { float u = (x - fx) * .88f + (y - fy) * .47f, v = -(x - fx) * .47f + (y - fy) * .88f, w = 2.1f * sinf(std::clamp((v + 2) / 6, 0.f, 1.f) * pi); put({255, 205, 20}, cover(std::max(fabsf(u) - w, fabsf(v - 1) - 3.2f))); }
      float edge_at = 1e9f, lift = 0; for (auto& p : puffs) { float e = hypotf(x - p.x, y - p.y) - p.r; if (e < edge_at) edge_at = e, lift = (p.y - y) / p.r; }
      put({142, 136, 126}, cover(edge_at)); put(mix({178, 176, 172}, {222, 221, 219}, std::clamp(.5f + lift * .6f, 0.f, 1.f)), cover(edge_at + .55f));
    }
    out[(size_t)j * n + i] = {c.r / 255, c.g / 255, c.b / 255, a};
  }
  return out;
}
