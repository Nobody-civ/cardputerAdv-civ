// Tiny software canvas: 320x170 RGB565, matching the CardputerZero LCD (/dev/fb0, stride 640).
// No dependencies; text uses the embedded DejaVu Sans Mono bitmaps (font_data.h).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "font_data.h"

namespace cz {

constexpr int kW = 320, kH = 170;

inline uint16_t rgb(int r, int g, int b) { return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
inline void unpack(uint16_t c, int& r, int& g, int& b) { r = ((c >> 11) & 31) * 255 / 31; g = ((c >> 5) & 63) * 255 / 63; b = (c & 31) * 255 / 31; }
inline uint16_t mix(uint16_t a, uint16_t b, int cov /*0..255 of b*/) {
  int ar, ag, ab, br, bg, bb; unpack(a, ar, ag, ab); unpack(b, br, bg, bb);
  return rgb((ar * (255 - cov) + br * cov) / 255, (ag * (255 - cov) + bg * cov) / 255, (ab * (255 - cov) + bb * cov) / 255);
}

namespace col {
const uint16_t bg = rgb(14, 16, 22), panel = rgb(26, 30, 40), line = rgb(52, 58, 74), text = rgb(222, 226, 235), dim = rgb(130, 138, 156),
               accent = rgb(96, 190, 255), good = rgb(110, 214, 130), warn = rgb(246, 196, 84), bad = rgb(244, 100, 100), gold = rgb(255, 214, 102),
               food = rgb(120, 200, 100), wood = rgb(190, 140, 80), stone = rgb(160, 168, 182), metal = rgb(120, 170, 220), know = rgb(190, 130, 240);
}

enum class Font { Small, Big };

class Canvas {
 public:
  explicit Canvas(int w = kW, int h = kH) : w_(w), h_(h), px_(static_cast<size_t>(w) * h, col::bg) {}
  int w() const { return w_; }
  int h() const { return h_; }
  uint16_t* data() { return px_.data(); }
  const uint16_t* data() const { return px_.data(); }
  uint16_t get(int x, int y) const { return px_[y * w_ + x]; }
  void clear(uint16_t c = col::bg) { std::fill(px_.begin(), px_.end(), c); }
  void pixel(int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < w_ && y < h_) px_[y * w_ + x] = c; }
  void rect(int x, int y, int w, int h, uint16_t c) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(w_, x + w), y1 = std::min(h_, y + h);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) px_[j * w_ + i] = c;
  }
  void frame(int x, int y, int w, int h, uint16_t c) { rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c); rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c); }
  void hline(int x, int y, int w, uint16_t c) { rect(x, y, w, 1, c); }
  void bar(int x, int y, int w, int h, float frac, uint16_t fill, uint16_t back = col::line) {
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    rect(x, y, w, h, back);
    rect(x, y, static_cast<int>(w * frac + 0.5f), h, fill);
  }
  static int charW(Font f) { return f == Font::Small ? font::kSmallW : font::kBigW; }
  static int charH(Font f) { return f == Font::Small ? font::kSmallH : font::kBigH; }
  int textWidth(const std::string& s, Font f = Font::Small) const { return static_cast<int>(s.size()) * charW(f); }
  // Draw text; returns x after the last glyph. Non-ASCII bytes print as '?'.
  int text(int x, int y, const std::string& s, uint16_t c = col::text, Font f = Font::Small) {
    int w = charW(f), h = charH(f);
    for (unsigned char ch : s) {
      if (ch < 32 || ch > 126) ch = '?';
      const unsigned char* g = f == Font::Small ? font::kSmallData[ch - 32] : font::kBigData[ch - 32];
      for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
          int a = g[j * w + i];
          if (!a) continue;
          int px = x + i, py = y + j;
          if (px < 0 || py < 0 || px >= w_ || py >= h_) continue;
          px_[py * w_ + px] = a > 250 ? c : mix(px_[py * w_ + px], c, a);
        }
      x += w;
    }
    return x;
  }
  int textRight(int xRight, int y, const std::string& s, uint16_t c = col::text, Font f = Font::Small) { return text(xRight - textWidth(s, f), y, s, c, f); }
  // Truncate with ".." so it fits maxW pixels.
  static std::string fit(const std::string& s, int maxW, Font f = Font::Small) {
    size_t maxC = static_cast<size_t>(std::max(0, maxW / charW(f)));
    if (s.size() <= maxC) return s;
    if (maxC <= 2) return s.substr(0, maxC);
    return s.substr(0, maxC - 2) + "..";
  }
  // PPM (P6) for tests / screenshots.
  bool savePpm(const std::string& path) const {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w_, h_);
    for (uint16_t c : px_) { int r, g, b; unpack(c, r, g, b); unsigned char o[3] = {static_cast<unsigned char>(r), static_cast<unsigned char>(g), static_cast<unsigned char>(b)}; std::fwrite(o, 1, 3, f); }
    std::fclose(f);
    return true;
  }
 private:
  int w_, h_;
  std::vector<uint16_t> px_;
};

}  // namespace cz
