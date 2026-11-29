// Small deterministic PRNG (xoshiro128**). State is saveable so a reloaded
// civilization continues exactly where it left off.
#pragma once
#include <cmath>
#include <cstdint>

namespace cz {

class Rng {
 public:
  explicit Rng(uint32_t seed = 1) { reseed(seed); }
  void reseed(uint32_t seed) {
    for (auto& w : s) {
      seed += 0x9E3779B9u;
      uint32_t z = seed;
      z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
      z = (z ^ (z >> 13)) * 0xC2B2AE35u;
      w = z ^ (z >> 16);
    }
    if (!(s[0] | s[1] | s[2] | s[3])) s[0] = 1;
  }
  uint32_t next() {
    uint32_t r = rotl(s[1] * 5, 7) * 9, t = s[1] << 9;
    s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t; s[3] = rotl(s[3], 11);
    return r;
  }
  float uniform() { return (next() >> 8) * (1.0f / 16777216.0f); }  // [0,1)
  float range(float a, float b) { return a + (b - a) * uniform(); }
  int irange(int a, int b) { return a + static_cast<int>(next() % static_cast<uint32_t>(b - a + 1)); }  // inclusive
  bool chance(float p) { return uniform() < p; }
  uint32_t s[4];

 private:
  static uint32_t rotl(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
};

}  // namespace cz
