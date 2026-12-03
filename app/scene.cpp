#include "scene.h"
#include <algorithm>
#include <cmath>

namespace cz {
namespace {

uint32_t hsh(uint32_t a) { a ^= a >> 16; a *= 0x7feb352du; a ^= a >> 15; a *= 0x846ca68bu; a ^= a >> 16; return a; }
uint16_t blend(uint16_t a, uint16_t b, float f) { return mix(a, b, static_cast<int>(std::max(0.f, std::min(1.f, f)) * 255)); }
struct RGB { int r, g, b; };
uint16_t pack(RGB c) { return rgb(c.r, c.g, c.b); }
uint16_t shade(uint16_t c, float f) { return blend(c, rgb(0, 0, 0), 1.f - f); }   // f<1 darkens

// ---- one themed palette per era
struct Theme { RGB skyDay, skyNight, ground, shirt; };
const Theme kTheme[ERA_COUNT] = {
  {{120, 180, 230}, {10, 14, 36}, {72, 128, 60}, {150, 100, 60}},     // Stone Age: hide
  {{125, 185, 230}, {10, 14, 36}, {150, 122, 72}, {200, 160, 90}},    // Bronze Age: linen, dry earth
  {{110, 170, 220}, {10, 14, 36}, {70, 120, 58}, {130, 80, 50}},      // Iron Age
  {{100, 175, 235}, {10, 14, 36}, {188, 170, 110}, {236, 232, 220}},  // Classical: togas
  {{140, 168, 200}, {10, 14, 36}, {80, 124, 60}, {170, 50, 50}},      // Medieval
  {{150, 185, 215}, {10, 14, 36}, {92, 122, 62}, {60, 90, 160}},      // Renaissance
  {{150, 148, 140}, {14, 14, 24}, {82, 80, 72}, {96, 96, 100}},       // Industrial: smog
  {{110, 170, 235}, {10, 14, 36}, {92, 98, 104}, {60, 150, 200}},     // Modern
  {{90, 150, 225}, {8, 12, 40}, {78, 90, 104}, {40, 170, 130}},       // Information
  {{28, 36, 84}, {10, 10, 34}, {132, 98, 88}, {232, 232, 240}},       // Space: dark sky, red ground, suits
  {{36, 46, 108}, {10, 12, 40}, {56, 68, 92}, {160, 172, 192}},       // Intelligence: robots
  {{58, 28, 100}, {20, 10, 50}, {40, 30, 70}, {190, 150, 255}},       // Pre-Singularity: light-forms
};

struct Ctx {
  Canvas& c;
  int x0, y0, w, h, gy;
  uint32_t t;
  float ft, night;
  int era;
  uint32_t seed;
  uint16_t sky = 0;

  void px(int x, int y, uint16_t col) { if (x >= x0 && x < x0 + w && y >= y0 && y < y0 + h) c.pixel(x, y, col); }
  void rect(int x, int y, int rw, int rh, uint16_t col) {
    int ax = std::max(x, x0), ay = std::max(y, y0), bx = std::min(x + rw, x0 + w), by = std::min(y + rh, y0 + h);
    if (bx > ax && by > ay) c.rect(ax, ay, bx - ax, by - ay, col);
  }
  void disc(int cx, int cy, int r, uint16_t col) {
    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) if (i * i + j * j <= r * r + r / 2) px(cx + i, cy + j, col);
  }
  void ring(int cx, int cy, int r, uint16_t col) {
    int n = std::max(12, r * 6);
    for (int k = 0; k < n; k++) { float a = 6.2831853f * k / n; px(cx + static_cast<int>(std::lround(std::cos(a) * r)), cy + static_cast<int>(std::lround(std::sin(a) * r)), col); }
  }
  void line(int xa, int ya, int xb, int yb, uint16_t col) {
    int dx = std::abs(xb - xa), dy = -std::abs(yb - ya), sx = xa < xb ? 1 : -1, sy = ya < yb ? 1 : -1, err = dx + dy;
    for (int guard = 0; guard < 400; guard++) {
      px(xa, ya, col);
      if (xa == xb && ya == yb) break;
      int e2 = 2 * err;
      if (e2 >= dy) { err += dy; xa += sx; }
      if (e2 <= dx) { err += dx; ya += sy; }
    }
  }
  void tri(int cx, int baseY, int halfW, int ht, uint16_t col) {        // apex up
    for (int j = 0; j < ht; j++) { int hw = halfW * (j + 1) / ht; rect(cx - hw, baseY - ht + j, 2 * hw + 1, 1, col); }
  }
  int fx(float f) const { return x0 + static_cast<int>(w * f); }
  bool lit() const { return night > 0.35f; }
};

// ---- scenery pieces
void flame(Ctx& k, int cx, int gy, int sz) {
  uint32_t f = hsh(k.t / 90 + cx);
  int a = sz + static_cast<int>(f % 3), b = sz / 2 + 1 + static_cast<int>((f >> 4) % 2);
  k.rect(cx - 1, gy - 1, 3, 1, rgb(90, 60, 40));
  k.rect(cx - 1, gy - 1 - a, 3, a, rgb(240, 110, 30));
  k.rect(cx, gy - 1 - b, 1, b, rgb(255, 220, 90));
}
void smoke(Ctx& k, int cx, int gy, int rise, uint16_t col, int n = 5) {
  for (int i = 0; i < n; i++) {
    float ph = std::fmod(k.ft * 0.5f + i * 0.2f + (cx % 7) * 0.13f, 1.f);
    int py = gy - static_cast<int>(ph * rise), pxx = cx + static_cast<int>(std::sin(ph * 5 + i) * 3) + static_cast<int>(ph * 4);
    int r = 1 + static_cast<int>(ph * 2);
    k.disc(pxx, py, r, blend(k.sky, col, 0.75f - ph * 0.6f));
  }
}
void tree(Ctx& k, int cx, int gy, int ht) {
  k.rect(cx, gy - ht / 2, 2, ht / 2, rgb(96, 64, 40));
  uint16_t leaf = shade(pack(kTheme[k.era].ground), 0.8f);
  k.disc(cx + 1, gy - ht / 2 - ht / 5, ht / 3 + 1, leaf);
}
void windows(Ctx& k, int bx, int by, int bw, int bh, int stepx, int stepy) {
  for (int j = by + 2; j < by + bh - 2; j += stepy)
    for (int i = bx + 2; i < bx + bw - 2; i += stepx) {
      bool on = k.lit() && (hsh(i * 31 + j * 17 + k.seed) % 5) < 3;
      k.rect(i, j, 2, 2, on ? rgb(255, 224, 120) : rgb(60, 80, 110));
    }
}
void crenels(Ctx& k, int x, int y, int w, uint16_t col) { for (int i = 0; i < w; i += 4) k.rect(x + i, y - 2, 2, 2, col); }

void drawMountains(Ctx& k) {
  // Background mountains/hills for depth
  const Theme& th = kTheme[k.era];
  uint16_t mountainCol = blend(pack(th.ground), rgb(100, 120, 150), 0.3f);
  uint16_t farMountain = blend(mountainCol, k.sky, 0.3f);
  uint16_t nearMountain = shade(mountainCol, 0.85f);
  
  // Rim lighting for sunset (warm edge on peaks)
  float dayPhase = std::fmod(k.ft / 90.f, 1.f);
  float rimFactor = 0.f;
  if (dayPhase > 0.70f && dayPhase < 0.80f) {
    rimFactor = std::min((dayPhase - 0.70f) * 10.f, (0.80f - dayPhase) * 10.f);
  } else if (dayPhase > 0.20f && dayPhase < 0.30f) {
    rimFactor = std::min((dayPhase - 0.20f) * 10.f, (0.30f - dayPhase) * 10.f);
  }
  
  // Far mountains (lighter, higher)
  for (int i = 0; i < 4; i++) {
    uint32_t hh = hsh(k.seed + i * 7919);
    float peakF = ((hh >> 8) % 80 + 10) / 100.f;
    int px = k.fx(peakF);
    int ph = 8 + (hh % 10);
    uint16_t mColor = farMountain;
    if (rimFactor > 0.3f) {
      mColor = blend(farMountain, rgb(255, 160, 80), rimFactor * 0.3f);
    }
    k.tri(px, k.gy, ph * 2, ph, mColor);
    // Snow cap with sunset rim
    uint16_t capColor = rgb(240, 240, 245);
    if (rimFactor > 0.f) {
      capColor = blend(capColor, rgb(255, 180, 100), rimFactor * 0.5f);
    }
    if (ph > 12) k.tri(px, k.gy - ph + 3, 4, 3, capColor);
  }
  
  // Near hills (darker, lower)
  for (int i = 0; i < 3; i++) {
    uint32_t hh = hsh(k.seed + 500 + i * 6271);
    float peakF = ((hh >> 8) % 70 + 15) / 100.f;
    int px = k.fx(peakF);
    int ph = 4 + (hh % 6);
    uint16_t hColor = nearMountain;
    if (rimFactor > 0.3f) {
      hColor = blend(nearMountain, rgb(255, 140, 60), rimFactor * 0.2f);
    }
    k.tri(px, k.gy, ph * 3, ph, hColor);
  }
}

// Era-specific props: farm animals, vehicles, cranes, turbines, lake
void eraProps(Ctx& k) {
  const int gy = k.gy, H = gy - k.y0;
  
  // Farm animals in agricultural eras (Bronze, Iron, Classical)
  if (k.era >= 1 && k.era <= 3) {
    for (int i = 0; i < 3; i++) {
      uint32_t ah = hsh(k.seed + i * 4001);
      float af = ((ah >> 8) % 60 + 10) / 100.f;
      int ax = k.fx(af);
      int ay = gy - 1 - ((ah >> 4) % 3);
      // Small sheep/goat
      k.rect(ax, ay - 2, 3, 2, rgb(220, 215, 200));
      k.rect(ax + 3, ay - 3, 2, 2, rgb(220, 215, 200));
      k.px(ax + 4, ay - 3, rgb(30, 30, 30));  // eye
      if (k.era == 1) {  // Bronze Age: irrigation channel
        if (i == 0) {
          k.rect(k.x0, gy - 1, k.w, 1, rgb(40, 80, 120));
        }
      }
    }
  }
  
  // Wind turbines in modern eras
  if (k.era >= 7 && k.era <= 9) {
    for (int i = 0; i < 2; i++) {
      uint32_t th = hsh(k.seed + 3000 + i * 7919);
      float tf = ((th >> 8) % 40 + 10) / 100.f;
      int tx = k.fx(tf);
      int tht = 20 + ((th >> 4) % 6);
      k.rect(tx, gy - tht, 1, tht, rgb(220, 220, 225));
      // Rotating blades
      int hubY = gy - tht;
      for (int b = 0; b < 3; b++) {
        float a = k.ft * 1.5f + b * 2.094f;
        int bx = tx + static_cast<int>(std::cos(a) * 8);
        int by = hubY + static_cast<int>(std::sin(a) * 8);
        k.line(tx, hubY, bx, by, rgb(220, 220, 225));
      }
    }
  }
  
  // Tower cranes in construction eras (Renaissance through Modern)
  if (k.era >= 5 && k.era <= 8) {
    uint32_t ch = hsh(k.seed + 5000);
    float cf = ((ch >> 8) % 30 + 70) / 100.f;
    int cx = k.fx(cf);
    int cht = 25 + ((ch >> 4) % 8);
    k.rect(cx, gy - cht, 2, cht, rgb(200, 180, 50));
    // Horizontal arm
    k.rect(cx - 12, gy - cht, 24, 1, rgb(200, 180, 50));
    // Counterweight
    k.rect(cx - 14, gy - cht, 2, 3, rgb(80, 80, 80));
    // Hook line
    k.line(cx + 8, gy - cht, cx + 8, gy - cht + 10, rgb(100, 100, 100));
    k.px(cx + 8, gy - cht + 10, rgb(60, 60, 60));
  }
  
  // Glowing trees in advanced eras
  if (k.era >= 10) {
    for (int i = 0; i < 2; i++) {
      uint32_t gh = hsh(k.seed + 7000 + i * 1009);
      float gf = ((gh >> 8) % 50 + 10) / 100.f;
      int gx = k.fx(gf);
      int ght = 15 + ((gh >> 4) % 5);
      k.rect(gx, gy - ght / 2, 2, ght / 2, rgb(60, 80, 40));
      // Glowing canopy
      float pulse = 0.5f + 0.5f * std::sin(k.ft * 2 + i * 3);
      uint16_t glowCol = blend(rgb(40, 80, 40), rgb(100, 255, 100), pulse);
      k.disc(gx + 1, gy - ght / 2 - 2, 4, glowCol);
    }
  }
}

void props(Ctx& k) {
  const int gy = k.gy, H = gy - k.y0;
  const uint16_t earth = pack(kTheme[k.era].ground);
  
  // Lake with boats in later eras
  if (k.era >= 7) {
    int lx = k.fx(0.05f);
    int lw = 40;
    uint16_t waterCol = blend(k.sky, rgb(30, 70, 120), 0.6f);
    // Sunset reflection on water
    float dayPhase = std::fmod(k.ft / 90.f, 1.f);
    float sunsetFactor = 0.f;
    if (dayPhase > 0.70f && dayPhase < 0.80f) {
      sunsetFactor = std::min((dayPhase - 0.70f) * 10.f, (0.80f - dayPhase) * 10.f);
    } else if (dayPhase > 0.20f && dayPhase < 0.30f) {
      sunsetFactor = std::min((dayPhase - 0.20f) * 10.f, (0.30f - dayPhase) * 10.f);
    }
    if (sunsetFactor > 0.f) {
      waterCol = blend(waterCol, rgb(255, 140, 60), sunsetFactor * 0.4f);
      // Golden shimmer on water surface
      for (int j = 0; j < 3; j++) {
        uint32_t sh = hsh(k.seed + j * 8001);
        int sx = lx + ((sh >> 8) % lw);
        k.px(sx, gy - 2, blend(waterCol, rgb(255, 200, 100), 0.6f));
      }
    }
    k.rect(lx, gy - 2, lw, 2, waterCol);
    // Small boat
    float boatF = std::fmod(k.ft * 0.1f, 1.f);
    int bx = lx + static_cast<int>(boatF * lw);
    k.rect(bx, gy - 4, 6, 2, rgb(140, 100, 60));
    k.rect(bx + 2, gy - 6, 2, 2, rgb(200, 200, 200));
  }
  
  // Street lamps at night in modern eras
  if (k.era >= 7 && k.lit()) {
    for (int i = 0; i < 3; i++) {
      uint32_t lh = hsh(k.seed + 9000 + i * 5009);
      float lf = ((lh >> 8) % 80 + 10) / 100.f;
      int lpx = k.fx(lf);
      k.rect(lpx, gy - 12, 1, 12, rgb(80, 80, 80));
      k.px(lpx, gy - 12, rgb(255, 230, 150));
      // Light glow
      k.disc(lpx, gy - 11, 2, blend(k.sky, rgb(255, 230, 150), 0.15f));
    }
  }
  
  switch (k.era) {
    case 0: {  // tents, fire, trees
      for (float f : {0.17f, 0.64f}) { int cx = k.fx(f); k.tri(cx, gy, 11, H / 2 + 2, rgb(168, 120, 78)); k.tri(cx, gy, 3, 5, rgb(40, 28, 20)); k.line(cx, gy - H / 2 - 3, cx, gy - H / 2 - 6, rgb(120, 90, 60)); }
      flame(k, k.fx(0.42f), gy, 5);
      tree(k, k.fx(0.93f), gy, H / 2 + 6); tree(k, k.fx(0.04f), gy, H / 2);
      smoke(k, k.fx(0.42f), gy - 8, 16, rgb(160, 160, 160), 3);
      break;
    }
    case 1: {  // mud-brick houses, fields
      for (float f : {0.14f, 0.5f}) {
        int cx = k.fx(f), bw = 22, bh = H / 2 + 2;
        k.rect(cx - bw / 2, gy - bh, bw, bh, rgb(196, 150, 100)); k.rect(cx - bw / 2 - 1, gy - bh - 2, bw + 2, 2, rgb(160, 118, 76));
        k.rect(cx - 2, gy - 8, 5, 8, rgb(60, 40, 28));
      }
      for (int i = 0; i < 5; i++) { int rx = k.fx(0.74f) + i * 6; k.rect(rx, gy - 3, 2, 3, rgb(90 + i * 8, 160, 70)); k.rect(rx + 2, gy - 1, 2, 1, rgb(120, 90, 60)); }
      flame(k, k.fx(0.32f), gy, 4);
      break;
    }
    case 2: {  // round thatched houses, palisade, forge
      for (int i = 0; i < 18; i++) { int px = k.x0 + 2 + i * (k.w / 18); k.rect(px, gy - H / 3, 2, H / 3, rgb(120, 86, 54)); k.px(px, gy - H / 3 - 1, rgb(140, 100, 66)); }
      for (float f : {0.2f, 0.58f}) { int cx = k.fx(f); k.rect(cx - 10, gy - 12, 20, 12, rgb(170, 140, 100)); k.tri(cx, gy - 12, 14, H / 2 - 4, rgb(190, 160, 70)); k.rect(cx - 2, gy - 7, 4, 7, rgb(50, 34, 24)); }
      int fxp = k.fx(0.84f); k.rect(fxp - 6, gy - 8, 12, 8, rgb(100, 100, 108)); flame(k, fxp, gy - 8, 4); smoke(k, fxp, gy - 14, 18, rgb(120, 120, 120), 3);
      break;
    }
    case 3: {  // temple + aqueduct
      int cx = k.fx(0.3f), tw = 46;
      k.rect(cx - tw / 2 - 2, gy - 3, tw + 4, 3, rgb(220, 214, 200)); k.rect(cx - tw / 2, gy - 6, tw, 3, rgb(232, 226, 212));
      for (int i = 0; i < 5; i++) k.rect(cx - tw / 2 + 3 + i * 9, gy - H / 2 - 4, 3, H / 2 - 2, rgb(244, 240, 228));
      k.rect(cx - tw / 2, gy - H / 2 - 7, tw, 3, rgb(226, 220, 204)); k.tri(cx, gy - H / 2 - 7, tw / 2, 9, rgb(236, 230, 214));
      int ax = k.fx(0.62f);
      for (int i = 0; i < 4; i++) { int bx = ax + i * 14; k.rect(bx, gy - H / 2 - 2, 14, H / 2 + 2, rgb(200, 180, 150)); k.rect(bx + 3, gy - H / 2 + 3, 8, H / 2 - 3, blend(k.sky, rgb(40, 60, 80), 0.2f)); }
      k.rect(ax, gy - H / 2 - 4, 56, 2, rgb(120, 170, 220));
      break;
    }
    case 4: {  // castle with waving flag + cottage
      int cx = k.fx(0.34f); uint16_t st = rgb(150, 150, 158), dk = rgb(112, 112, 122);
      k.rect(cx - 18, gy - H / 2 - 2, 36, H / 2 + 2, st); crenels(k, cx - 18, gy - H / 2 - 2, 36, st);
      for (int s : {-1, 1}) { int tx = cx + s * 20; k.rect(tx - 5, gy - H + 4, 10, H - 4, dk); crenels(k, tx - 5, gy - H + 4, 10, dk); k.rect(tx - 1, gy - H + 9, 2, 5, rgb(20, 20, 30)); }
      k.rect(cx - 4, gy - 12, 8, 12, rgb(70, 46, 30)); k.tri(cx, gy - 12, 4, 3, rgb(70, 46, 30));
      int fy = gy - H + 4; k.line(cx + 20, fy - 1, cx + 20, fy - 9, rgb(80, 80, 80));
      for (int i = 0; i < 7; i++) k.rect(cx + 21 + i, fy - 9 + static_cast<int>(std::sin(k.ft * 6 + i * 0.8f) * 1.4f), 1, 4, rgb(200, 40, 40));
      int hx = k.fx(0.78f); k.rect(hx - 9, gy - 11, 18, 11, rgb(196, 170, 130)); k.tri(hx, gy - 11, 12, 9, rgb(140, 70, 50)); k.rect(hx - 2, gy - 7, 4, 7, rgb(60, 40, 28));
      break;
    }
    case 5: {  // windmill + domed cathedral
      int mx = k.fx(0.26f);
      k.tri(mx, gy, 9, H - 10, rgb(214, 196, 160));
      int hubY = gy - H + 8;
      for (int b = 0; b < 4; b++) { float a = k.ft * 0.9f + b * 1.5708f; k.line(mx, hubY, mx + static_cast<int>(std::cos(a) * 13), hubY + static_cast<int>(std::sin(a) * 13), rgb(120, 90, 60)); }
      k.disc(mx, hubY, 1, rgb(70, 50, 36));
      int cx = k.fx(0.68f);
      k.rect(cx - 16, gy - H / 2, 32, H / 2, rgb(224, 206, 176)); k.rect(cx - 3, gy - H / 2 - 4, 6, 4, rgb(224, 206, 176));
      k.disc(cx, gy - H / 2 - 1, 11, rgb(120, 150, 150)); k.rect(cx - 12, gy - H / 2, 24, 12, rgb(224, 206, 176)); k.line(cx, gy - H / 2 - 12, cx, gy - H / 2 - 17, rgb(230, 200, 90));
      k.rect(cx - 3, gy - 9, 6, 9, rgb(80, 56, 40));
      break;
    }
    case 6: {  // factory, chimneys, train
      int cx = k.fx(0.3f); uint16_t br = rgb(150, 84, 66);
      k.rect(cx - 30, gy - H / 2, 60, H / 2, br);
      for (int i = 0; i < 4; i++) k.tri(cx - 24 + i * 15, gy - H / 2, 7, 7, shade(br, 0.8f));
      windows(k, cx - 30, gy - H / 2, 60, H / 2, 6, 5);
      for (int s : {-1, 1}) { int tx = cx + s * 22; k.rect(tx - 3, gy - H + 4, 6, H - 4 - H / 2 + 2, rgb(104, 62, 52)); smoke(k, tx, gy - H + 4, 22, rgb(70, 70, 76), 6); }
      int ty = gy - 1; k.rect(k.x0, ty, k.w, 1, rgb(60, 56, 52));
      int span = k.w + 60, tx = k.x0 + static_cast<int>(std::fmod(k.ft * 22.f, static_cast<float>(span))) - 50;
      k.rect(tx, ty - 6, 12, 6, rgb(40, 40, 46)); k.rect(tx + 8, ty - 9, 3, 3, rgb(40, 40, 46)); smoke(k, tx + 9, ty - 10, 10, rgb(190, 190, 190), 3);
      for (int i = 1; i <= 2; i++) k.rect(tx - i * 14, ty - 5, 12, 5, i == 1 ? rgb(150, 100, 50) : rgb(90, 110, 140));
      break;
    }
    case 7: {  // skyscrapers, road, car
      struct B { float f; int w; float hf; RGB c; } bs[] = {{0.08f, 20, 0.62f, {120, 130, 150}}, {0.28f, 24, 0.95f, {96, 112, 140}}, {0.5f, 18, 0.7f, {140, 146, 160}}, {0.7f, 26, 0.85f, {104, 120, 146}}, {0.9f, 16, 0.5f, {128, 134, 150}}};
      for (auto& b : bs) { int bh = static_cast<int>((H - 3) * b.hf), bx = k.fx(b.f) - b.w / 2; k.rect(bx, gy - bh, b.w, bh, pack(b.c)); windows(k, bx, gy - bh, b.w, bh, 4, 4); }
      k.rect(k.x0, gy - 2, k.w, 2, rgb(60, 62, 68));
      int span = k.w + 30, cx = k.x0 + static_cast<int>(std::fmod(k.ft * 28.f, static_cast<float>(span))) - 15;
      k.rect(cx, gy - 5, 10, 3, rgb(220, 60, 50)); k.rect(cx + 2, gy - 7, 6, 2, rgb(180, 220, 250)); if (k.lit()) k.rect(cx + 10, gy - 4, 2, 1, rgb(255, 240, 160));
      break;
    }
    case 8: {  // glass towers, antenna, dish, billboard
      for (float f : {0.12f, 0.4f, 0.82f}) {
        int bw = 16, bh = static_cast<int>(H * (f < 0.3f ? 0.7f : f < 0.5f ? 0.95f : 0.6f)), bx = k.fx(f) - bw / 2;
        k.rect(bx, gy - bh, bw, bh, rgb(70, 110, 150)); k.rect(bx + 1, gy - bh, 3, bh, rgb(120, 170, 210)); windows(k, bx, gy - bh, bw, bh, 4, 4);
        k.line(bx + bw / 2, gy - bh, bx + bw / 2, gy - bh - 6, rgb(180, 180, 190));
        if ((k.t / 600 + bx) % 2) k.px(bx + bw / 2, gy - bh - 7, rgb(255, 60, 60));
      }
      int dx = k.fx(0.62f); k.rect(dx - 1, gy - 12, 2, 12, rgb(160, 160, 170));
      float a = k.ft * 0.8f; int ex = static_cast<int>(std::cos(a) * 8), ey = static_cast<int>(std::sin(a) * 3);
      k.line(dx - ex, gy - 14 - ey, dx + ex, gy - 14 + ey, rgb(230, 230, 240)); k.disc(dx + ex, gy - 14 + ey, 1, rgb(255, 255, 255));
      int bx = k.fx(0.5f) + 6; uint16_t neon[] = {rgb(255, 70, 160), rgb(70, 220, 255), rgb(255, 220, 70)};
      k.rect(bx, gy - 16, 14, 8, rgb(20, 24, 40)); k.rect(bx + 1, gy - 15, 12, 6, neon[(k.t / 700) % 3]);
      break;
    }
    case 9: {  // dome base, rocket launch cycle
      int dx = k.fx(0.2f); k.disc(dx, gy, 15, blend(k.sky, rgb(160, 210, 255), 0.45f)); k.rect(dx - 16, gy, 32, 1, earth);
      k.rect(dx - 15, gy - 2, 30, 2, rgb(190, 190, 200));
      int rx = k.fx(0.7f); float cyc = std::fmod(k.ft, 22.f); int lift = cyc < 13.f ? 0 : static_cast<int>((cyc - 13.f) * (cyc - 13.f) * 1.2f);
      int top = gy - H + 8 - lift, bot = top + H - 10;
      k.rect(rx - 6, gy - 3, 12, 3, rgb(100, 100, 110));
      if (lift < H + 10) {
        k.rect(rx - 3, top + 6, 6, bot - top - 6, rgb(240, 240, 245)); k.tri(rx, top + 6, 3, 7, rgb(220, 60, 60));
        k.tri(rx - 5, bot, 2, 6, rgb(220, 60, 60)); k.tri(rx + 5, bot, 2, 6, rgb(220, 60, 60)); k.disc(rx, top + 12, 1, rgb(100, 160, 220));
        if (cyc > 10.f && cyc < 22.f) { int fl = 3 + static_cast<int>(hsh(k.t / 60) % 4) + (lift > 0 ? 4 : 0); k.rect(rx - 1, bot, 3, fl, rgb(255, 180, 60)); k.rect(rx, bot, 1, fl + 2, rgb(255, 250, 200)); }
        if (lift > 0) smoke(k, rx, bot + 4, 12, rgb(220, 220, 220), 4);
      }
      break;
    }
    case 10: {  // sleek towers, maglev, drones
      for (float f : {0.14f, 0.46f, 0.78f}) {
        int bw = 10, bh = static_cast<int>(H * (f < 0.3f ? 0.8f : f < 0.6f ? 0.97f : 0.7f)), bx = k.fx(f) - bw / 2;
        k.rect(bx, gy - bh, bw, bh, rgb(40, 54, 90)); k.tri(bx + bw / 2, gy - bh, bw / 2, 6, rgb(40, 54, 90));
        float pulse = 0.5f + 0.5f * std::sin(k.ft * 2 + f * 9);
        k.rect(bx + bw / 2 - 1, gy - bh + 4, 2, bh - 6, blend(rgb(30, 80, 120), rgb(90, 240, 255), pulse));
      }
      k.rect(k.x0, gy - H / 3, k.w, 1, rgb(70, 220, 240));
      int span = k.w + 40, mx = k.x0 + static_cast<int>(std::fmod(k.ft * 60.f, static_cast<float>(span))) - 30;
      k.rect(mx, gy - H / 3 - 3, 24, 3, rgb(210, 230, 240)); k.rect(mx + 18, gy - H / 3 - 3, 6, 3, rgb(90, 240, 255));
      for (int i = 0; i < 3; i++) {
        int dx = k.fx(0.2f + i * 0.28f) + static_cast<int>(std::sin(k.ft * 0.9f + i * 2) * 14), dy = k.y0 + 8 + i * 5 + static_cast<int>(std::sin(k.ft * 1.7f + i) * 3);
        k.rect(dx - 2, dy, 5, 2, rgb(200, 210, 230)); k.px(dx - 3, dy - 1, rgb(160, 170, 190)); k.px(dx + 3, dy - 1, rgb(160, 170, 190));
        if ((k.t / 300 + i) % 2) k.px(dx, dy + 2, rgb(90, 240, 255));
      }
      break;
    }
    default: {  // Pre-Singularity: the great orb
      int cx = k.fx(0.5f), cy = gy - H / 2 - 2; float p = 0.5f + 0.5f * std::sin(k.ft * 1.6f);
      int r = H / 5 + static_cast<int>(p * 3);
      for (int i = 4; i >= 1; i--) k.disc(cx, cy, r + i * 3, blend(k.sky, rgb(170, 110, 255), 0.07f * (5 - i) * (0.6f + p * 0.6f)));
      k.disc(cx, cy, r, rgb(235, 220, 255)); k.disc(cx, cy, r / 2, rgb(255, 255, 255));
      for (int i = 0; i < 3; i++) k.ring(cx, cy, r + 8 + i * 5 + static_cast<int>(std::fmod(k.ft * 6 + i * 5, 15)), blend(k.sky, rgb(200, 160, 255), 0.5f));
      for (float f : {0.1f, 0.22f, 0.78f, 0.9f}) {
        int tx = k.fx(f), th = H / 2 + static_cast<int>(hsh(tx) % 8);
        k.rect(tx - 2, gy - th, 4, th, rgb(60, 40, 110)); k.line(tx, gy - th, cx, cy, blend(k.sky, rgb(190, 140, 255), 0.25f + 0.25f * p));
      }
      break;
    }
  }
  (void)earth;
}

// ---- people
int toolGroup(int era) { return era <= 2 ? 0 : era <= 4 ? 1 : era <= 7 ? 2 : 3; }

void person(Ctx& k, int ax, int gy, int dir, bool moving, int role, bool working, int seedv) {
  const Theme& th = kTheme[k.era];
  const int grp = toolGroup(k.era);
  // Varied skin tones
  uint32_t skinHash = hsh(seedv * 31 + k.seed);
  int skinVar = (skinHash >> 8) % 4;
  uint16_t skin = skinVar == 0 ? rgb(224, 178, 140) : skinVar == 1 ? rgb(210, 160, 120) : skinVar == 2 ? rgb(180, 130, 90) : rgb(140, 90, 60);
  uint16_t shirt = pack(th.shirt);
  uint16_t head = skin;
  if (k.era == 10) { head = rgb(190, 200, 215); shirt = blend(pack(th.shirt), rgb(90, 100, 120), 0.3f); }
  if (k.era == 11) { float f = 0.5f + 0.5f * std::sin(k.ft * 2 + seedv); head = blend(rgb(210, 180, 255), rgb(255, 255, 255), f); shirt = blend(rgb(140, 90, 230), rgb(190, 150, 255), f); }
  if (role == 2 && k.era >= 3 && k.era <= 4) shirt = shade(shirt, 0.75f);
  if (k.era == 11) for (int i = 2; i >= 1; i--) k.disc(ax, gy - 9, 7 + i, blend(k.sky, rgb(160, 110, 255), 0.07f * (3 - i)));
  int frame = moving ? static_cast<int>((k.t / 140 + seedv) % 2) : 0;
  uint16_t legc = shade(shirt, 0.6f);
  k.rect(ax - 2, gy - 4, 2, frame == 0 ? 4 : 3, legc);
  k.rect(ax, gy - 4, 2, frame == 1 ? 4 : (moving ? 3 : 4), legc);
  k.rect(ax - 2, gy - 10, 4, 6, shirt);
  k.rect(ax - 2, gy - 14, 4, 4, head);
  k.px(ax + (dir > 0 ? 1 : -2), gy - 13, k.era >= 10 ? rgb(90, 240, 255) : rgb(30, 24, 20));
  if (k.era <= 2) k.rect(ax - 2, gy - 15, 4, 1, rgb(70, 50, 36));                     // hair
  if (k.era == 3 && role != 2) k.rect(ax - 2, gy - 15, 4, 1, rgb(60, 140, 60));        // laurel
  if (k.era == 4 && role == 2) k.rect(ax - 2, gy - 15, 4, 2, rgb(150, 150, 160));      // helm
  if (k.era >= 6 && k.era <= 8 && role < 2) k.rect(ax - 2, gy - 15, 4, 1, rgb(240, 200, 40));   // hard hat
  if (k.era == 9) k.rect(ax - 3, gy - 15, 6, 1, rgb(180, 220, 255));                   // helmet visor ring

  int hx = ax + dir * 3, hy = gy - 8;
  k.px(ax + dir * 2, hy, skin);
  bool sw = working && ((k.t / 260 + seedv) % 2 == 0);
  switch (role) {
    case 0:   // worker
      if (grp == 0 || grp == 1) {
        int ex = hx + dir * 3, ey = hy + (working ? (sw ? 3 : -5) : -4);
        k.line(hx, hy, ex, ey, rgb(120, 86, 54)); k.rect(ex - (dir < 0 ? 1 : 0), ey, 2, 1, grp == 0 ? rgb(130, 130, 130) : rgb(210, 214, 222));
        if (working && sw) k.px(ex + dir * 2, ey + 1, rgb(150, 110, 70));                    // clod of earth
      } else if (grp == 2) {
        k.rect(hx, hy - 1, 4, 2, rgb(150, 154, 160));
        if (working && sw) { k.px(hx + dir * 4, hy - 2, rgb(255, 230, 90)); k.px(hx + dir * 3, hy - 3, rgb(255, 160, 40)); }
      } else {
        k.rect(hx, hy - 3, 3, 4, rgb(20, 30, 50)); k.rect(hx, hy - 3, 3, 3, (working && sw) ? rgb(120, 255, 200) : rgb(70, 190, 240));
      }
      break;
    case 1:   // builder
      if (grp < 3) {
        int up = working ? (sw ? 1 : -4) : -3;
        k.line(hx, hy, hx + dir * 2, hy + up, rgb(120, 86, 54)); k.rect(hx + dir * 2 - 1, hy + up - 1, 3, 2, grp == 2 ? rgb(70, 70, 76) : rgb(110, 110, 116));
        if (working && sw) { k.px(hx + dir * 4, hy + 2, rgb(255, 230, 120)); k.px(hx + dir * 5, hy + 1, rgb(255, 180, 60)); }
      } else {
        int ex = hx + dir * 5; k.line(hx, hy, ex, hy - 2, rgb(170, 180, 200));
        if (working) { uint16_t sp = (k.t / 90) % 2 ? rgb(120, 255, 255) : rgb(255, 255, 255); k.px(ex + dir, hy - 2, sp); k.px(ex + dir, hy - 3, sp); k.px(ex + dir * 2, hy - 1, sp); }
      }
      break;
    case 2:   // guard
      if (grp == 0) { k.line(hx, gy - 1, hx, gy - 17, rgb(130, 96, 60)); k.rect(hx - 1, gy - 20, 2, 3, rgb(150, 150, 156)); }
      else if (grp == 1) { k.line(hx, hy, hx + dir * 4, hy - 5, rgb(214, 218, 226)); k.disc(ax - dir * 3, hy, 3, rgb(150, 60, 50)); k.disc(ax - dir * 3, hy, 1, rgb(230, 200, 90)); }
      else if (grp == 2) { k.line(hx - dir, hy, hx + dir * 6, hy - 1, rgb(70, 70, 78)); k.px(hx + dir * 6, hy - 1, rgb(160, 160, 170)); }
      else { k.line(hx - dir, hy, hx + dir * 6, hy - 1, rgb(190, 200, 220)); k.px(hx + dir * 7, hy - 1, (k.t / 400) % 2 ? rgb(90, 240, 255) : rgb(255, 255, 255)); }
      break;
    default:  // scholar
      if (grp == 0) { k.line(hx, hy, hx, hy - 5, rgb(120, 86, 54)); flame(k, hx, hy - 5, 2); }
      else if (grp == 1) { k.rect(hx, hy - 2, 3, 4, rgb(232, 218, 170)); k.px(hx + 1, hy - 1, rgb(120, 90, 60)); }
      else if (grp == 2) { k.rect(hx, hy - 2, 4, 3, rgb(160, 50, 50)); k.rect(hx, hy - 2, 4, 1, rgb(236, 230, 214)); }
      else {
        int fl = static_cast<int>(hsh(k.t / 120 + seedv) % 3);
        k.rect(hx - 1, hy - 8 - fl / 2, 6, 5, blend(k.sky, rgb(90, 240, 255), 0.55f)); k.rect(hx, hy - 7 - fl / 2, 4, 1, rgb(220, 255, 255)); k.rect(hx, hy - 5 - fl / 2, 3, 1, rgb(220, 255, 255));
      }
      break;
  }
}

void sky(Ctx& k) {
  const Theme& th = kTheme[k.era];
  uint16_t dayTop = pack(th.skyDay), nightTop = pack(th.skyNight);
  uint16_t top = blend(nightTop, dayTop, 1.f - k.night);
  uint16_t bot = blend(top, rgb(255, 214, 160), 0.22f * (1.f - k.night));
  if (k.era >= 9) bot = blend(top, rgb(120, 90, 200), 0.3f);
  
  // Sunset/dawn tinting (warm orange glow during transitions)
  float dayPhase = std::fmod(k.ft / 90.f, 1.f);
  // Sunrise ~0.25, Sunset ~0.75
  float sunsetFactor = 0.f;
  // Near sunset (0.70-0.80) or sunrise (0.20-0.30)
  if (dayPhase > 0.70f && dayPhase < 0.80f) {
    // Ramp up then down through the transition
    sunsetFactor = std::min((dayPhase - 0.70f) * 10.f, (0.80f - dayPhase) * 10.f);
  } else if (dayPhase > 0.20f && dayPhase < 0.30f) {
    sunsetFactor = std::min((dayPhase - 0.20f) * 10.f, (0.30f - dayPhase) * 10.f);
  }
  if (sunsetFactor > 0.f && k.night < 0.5f) {
    // Blend sky with warm orange/red during sunset
    uint16_t warmGlow = blend(top, rgb(255, 120, 50), sunsetFactor * 0.35f);
    uint16_t warmBot = blend(bot, rgb(255, 80, 30), sunsetFactor * 0.45f);
    for (int j = 0; j < k.h; j++) k.c.rect(k.x0, k.y0 + j, k.w, 1, blend(warmGlow, warmBot, static_cast<float>(j) / k.h));
    k.sky = blend(warmGlow, warmBot, 0.5f);
  } else {
    for (int j = 0; j < k.h; j++) k.c.rect(k.x0, k.y0 + j, k.w, 1, blend(top, bot, static_cast<float>(j) / k.h));
    k.sky = blend(top, bot, 0.5f);
  }
  float stars = std::max(k.night, k.era >= 9 ? 0.9f : 0.f);
  if (stars > 0.25f)
    for (int i = 0; i < 26; i++) {
      uint32_t hh = hsh(i * 977 + k.seed);
      int sx = k.x0 + static_cast<int>(hh % k.w), sy = k.y0 + static_cast<int>((hh >> 8) % std::max(1, k.h - 14));
      if (((k.t / 500 + i) % 7) != 0) k.px(sx, sy, rgb(220, 224, 255));
    }
  // Drifting clouds (daytime only)
  if (k.night < 0.5f && k.era < 9) {
    for (int i = 0; i < 3; i++) {
      uint32_t hh = hsh(k.seed + i * 997);
      float cloudF = ((hh >> 8) % 100) / 100.f;
      float drift = std::fmod(k.ft * 0.015f + cloudF, 1.2f) - 0.1f;
      if (drift < 0.f || drift > 1.f) continue;
      int cx = k.x0 + static_cast<int>(k.w * drift);
      int cy = k.y0 + 4 + i * 6;
      uint16_t cloudCol = rgb(245, 245, 250);
      for (int j = 0; j < 6; j++) {
        uint32_t ph = hsh(hh + j * 31);
        int ox = static_cast<int>((ph % 5) - 2);
        int oy = static_cast<int>((ph >> 8) % 3) - 1;
        k.px(cx + ox, cy + oy, cloudCol);
      }
    }
  }
  // sun / moon crossing the sky
  float day = std::fmod(k.ft / 90.f, 1.f);            // 0..1 over one day
  float ang = day * 6.2831853f;
  int sxp = k.x0 + static_cast<int>((0.5f + 0.42f * std::sin(ang)) * k.w), syp = k.gy - 6 - static_cast<int>((std::cos(ang) * 0.5f + 0.5f) * (k.gy - k.y0 - 14));
  if (k.night < 0.6f && k.era < 9) { k.disc(sxp, syp, 3, blend(k.sky, rgb(255, 236, 150), 0.95f)); }
  else if (k.era < 9) k.disc(k.fx(0.82f), k.y0 + 8, 3, rgb(232, 232, 220));
  else if (k.era == 9) k.disc(k.fx(0.86f), k.y0 + 9, 4, rgb(200, 150, 120));
  // far-away life in the sky
  if (k.era <= 5) {
    int bx = k.x0 + static_cast<int>(std::fmod(k.ft * 14.f + k.seed % 50, static_cast<float>(k.w + 20))) - 10, by = k.y0 + 6 + static_cast<int>(std::sin(k.ft * 2) * 2);
    bool up = (k.t / 180) % 2; uint16_t bc = rgb(40, 40, 50);
    k.px(bx, by + (up ? 0 : 1), bc); k.px(bx + 1, by + 1, bc); k.px(bx + 2, by + (up ? 0 : 1), bc);
  } else if (k.era == 7 || k.era == 8) {
    int bx = k.w - static_cast<int>(std::fmod(k.ft * 20.f, static_cast<float>(k.w + 40))) + k.x0, by = k.y0 + 6;
    k.rect(bx, by, 5, 1, rgb(230, 230, 240)); k.px(bx + 1, by - 1, rgb(230, 230, 240));
    for (int i = 1; i < 14; i++) k.px(bx + 5 + i, by, blend(k.sky, rgb(255, 255, 255), 0.5f - i * 0.035f));
  } else if (k.era >= 9) {
    int sx = k.x0 + static_cast<int>(std::fmod(k.ft * 9.f + 40, static_cast<float>(k.w))), sy = k.y0 + 4 + (sx - k.x0) / 8;
    k.px(sx, sy, rgb(255, 255, 255));
  }
}

}  // namespace

void drawScript(Canvas& c, int x, int y, int w, int h, const std::vector<uint8_t>& s, uint32_t nowMs) {
  if (w < 8 || h < 8) return;
  Ctx k{c, x, y, w, h, y + h - 1, nowMs, nowMs / 1000.f, 0.f, 0, 0};
  c.rect(x, y, w, h, rgb(0, 0, 0));
  const float sc = std::min(w, h) / 255.f;
  auto X = [&](int v) { return x + static_cast<int>(v * (w - 1) / 255.f + 0.5f); };
  auto Y = [&](int v) { return y + static_cast<int>(v * (h - 1) / 255.f + 0.5f); };
  size_t p = 0;
  auto need = [&](size_t n) { return p + n <= s.size(); };
  auto col3 = [&](size_t i) { return rgb(s[i], s[i + 1], s[i + 2]); };
  for (int guard = 0; guard < 256 && p < s.size(); guard++) {
    uint8_t op = s[p++];
    switch (op) {
      case 1: {  // sky gradient
        if (!need(6)) return;
        uint16_t a = col3(p), b = col3(p + 3); p += 6;
        for (int j = 0; j < h; j++) c.rect(x, y + j, w, 1, blend(a, b, static_cast<float>(j) / h));
        k.sky = blend(a, b, 0.5f);
        break;
      }
      case 2: { if (!need(7)) return; k.rect(X(s[p]), Y(s[p + 1]), std::max(1, static_cast<int>(s[p + 2] * w / 255.f)), std::max(1, static_cast<int>(s[p + 3] * h / 255.f)), col3(p + 4)); p += 7; break; }
      case 3: {  // pulsing disc
        if (!need(8)) return;
        float pulse = std::sin(k.ft * s[p + 4] * 0.2f) * s[p + 3] * sc;
        k.disc(X(s[p]), Y(s[p + 1]), std::max(1, static_cast<int>(s[p + 2] * sc + pulse)), col3(p + 5)); p += 8; break;
      }
      case 4: {  // expanding ring
        if (!need(7)) return;
        float ph = std::fmod(k.ft * s[p + 3] * 0.02f, 1.f), r = s[p + 2] * sc * (1.f + ph);
        k.ring(X(s[p]), Y(s[p + 1]), std::max(1, static_cast<int>(r)), blend(k.sky, col3(p + 4), 1.f - ph)); p += 7; break;
      }
      case 5: { if (!need(7)) return; k.line(X(s[p]), Y(s[p + 1]), X(s[p + 2]), Y(s[p + 3]), col3(p + 4)); p += 7; break; }
      case 6: {  // orbiting dots
        if (!need(9)) return;
        int n = std::min<int>(s[p + 4], 24), sz = std::max(1, static_cast<int>(s[p + 5] * sc));
        for (int i = 0; i < n; i++) {
          float a = k.ft * s[p + 3] * 0.05f + 6.2831853f * i / std::max(1, n);
          int dx = static_cast<int>(std::cos(a) * s[p + 2] * sc), dy = static_cast<int>(std::sin(a) * s[p + 2] * sc * 0.45f);
          k.rect(X(s[p]) + dx - sz / 2, Y(s[p + 1]) + dy - sz / 2, sz, sz, col3(p + 6));
        }
        p += 9; break;
      }
      case 7: {  // twinkling stars
        if (!need(4)) return;
        int n = std::min<int>(s[p], 120);
        for (int i = 0; i < n; i++) { uint32_t hh = hsh(i * 2654435761u + 77); if (((nowMs / 500 + i) % 6) != 0) k.px(x + static_cast<int>(hh % w), y + static_cast<int>((hh >> 9) % h), col3(p + 1)); }
        p += 4; break;
      }
      case 8: {  // pulsing beam
        if (!need(7)) return;
        float f = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(k.ft * 3.f + s[p]));
        k.line(X(s[p]), Y(s[p + 1]), X(s[p + 2]), Y(s[p + 3]), blend(k.sky, col3(p + 4), f)); p += 7; break;
      }
      default: return;                       // unknown op: stop rather than guess
    }
  }
}

const std::vector<uint8_t>& collectiveScript() {
  static const std::vector<uint8_t> s = {
    1, 4, 10, 30, 10, 60, 90,  7, 70, 200, 230, 255,
    8, 0, 255, 128, 128, 80, 220, 255,  8, 255, 255, 128, 128, 80, 220, 255,
    4, 128, 128, 30, 5, 120, 230, 255,  4, 128, 128, 54, 3, 90, 190, 230,
    3, 128, 128, 36, 5, 8, 20, 120, 160,  3, 128, 128, 22, 3, 12, 140, 230, 255,  3, 128, 128, 10, 3, 16, 255, 255, 255,
    6, 128, 128, 90, 8, 8, 8, 120, 255, 220,  6, 128, 128, 60, 12, 5, 6, 255, 255, 255,
    2, 0, 246, 255, 10, 10, 40, 60};
  return s;
}

int sceneActorCount(int pop) { return pop < 40 ? 2 : pop < 400 ? 3 : pop < 4000 ? 4 : pop < 40000 ? 5 : 6; }

void drawScene(Canvas& c, int x, int y, int w, int h, int era, uint32_t nowMs, uint32_t seed, int pop) {
  if (w < 40 || h < 24) return;
  era = era < 0 ? 0 : era > ERA_COUNT - 1 ? ERA_COUNT - 1 : era;
  Ctx k{c, x, y, w, h, y + h - 7, nowMs, nowMs / 1000.f, 0.f, era, seed};
  float day = std::fmod(k.ft / 90.f, 1.f);
  k.night = std::max(0.f, std::min(1.f, 0.5f - 0.75f * std::cos(day * 6.2831853f)));   // dark ~1/3 of each 90 s day
  sky(k);
  uint16_t gnd = pack(kTheme[era].ground);
  gnd = blend(gnd, rgb(0, 0, 0), 0.45f * k.night);
  k.rect(x, k.gy, w, 7, gnd);
  k.rect(x, k.gy, w, 1, shade(gnd, 0.75f));
  for (int i = 0; i < w; i += 7) k.px(x + i + static_cast<int>(hsh(i + seed) % 5), k.gy + 2 + static_cast<int>(hsh(i * 3 + seed) % 4), shade(gnd, 0.85f));
  drawMountains(k);
  props(k);
  eraProps(k);

  // villagers: each follows a repeating schedule (walk out, work, walk back, rest) that is a pure function of the clock
  const int n = sceneActorCount(pop);
  for (int i = 0; i < n; i++) {
    uint32_t hh = hsh(seed * 131 + i * 7919);
    uint32_t cycle = 15000 + hh % 5000;
    uint32_t tt = (nowMs + (hh >> 7) % cycle) % cycle;
    float u = static_cast<float>(tt) / cycle;
    float homeF = (i + 0.5f) / n, spotF = homeF + ((hh >> 3) & 1 ? 0.13f : -0.13f);
    spotF = std::max(0.05f, std::min(0.95f, spotF));
    float f; bool moving = false, working = false; int dir;
    int toDir = spotF >= homeF ? 1 : -1;
    if (u < 0.28f) { f = homeF + (spotF - homeF) * (u / 0.28f); moving = true; dir = toDir; }
    else if (u < 0.58f) { f = spotF; working = true; dir = toDir; }
    else if (u < 0.86f) { f = spotF + (homeF - spotF) * ((u - 0.58f) / 0.28f); moving = true; dir = -toDir; }
    else { f = homeF; dir = (u < 0.93f) ? -toDir : toDir; }                       // rest, glancing around
    int role = i % 4;
    if (role == 2 && working) { working = false; }                                  // guards keep watch instead of working
    int ax = x + static_cast<int>(w * f), gyi = k.gy + 5 - (i % 2) * 3;
    person(k, ax, gyi, dir, moving, role, working, static_cast<int>(hh % 97));
  }
}

}  // namespace cz
