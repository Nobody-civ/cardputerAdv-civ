#include "ed25519.h"
#include <vector>

namespace cz {

namespace {

using i64 = int64_t;
using gf = i64[16];

// Generated from the curve/SHA-512 definitions (not hand-typed).
const gf gf0 = {0}, gf1 = {1};
const gf kD  = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
const gf kD2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
const gf kX  = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
const gf kY  = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
const gf kI  = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};
const uint64_t kSha512K[80] = {
  0x428a2f98d728ae22ULL,
  0x7137449123ef65cdULL,
  0xb5c0fbcfec4d3b2fULL,
  0xe9b5dba58189dbbcULL,
  0x3956c25bf348b538ULL,
  0x59f111f1b605d019ULL,
  0x923f82a4af194f9bULL,
  0xab1c5ed5da6d8118ULL,
  0xd807aa98a3030242ULL,
  0x12835b0145706fbeULL,
  0x243185be4ee4b28cULL,
  0x550c7dc3d5ffb4e2ULL,
  0x72be5d74f27b896fULL,
  0x80deb1fe3b1696b1ULL,
  0x9bdc06a725c71235ULL,
  0xc19bf174cf692694ULL,
  0xe49b69c19ef14ad2ULL,
  0xefbe4786384f25e3ULL,
  0x0fc19dc68b8cd5b5ULL,
  0x240ca1cc77ac9c65ULL,
  0x2de92c6f592b0275ULL,
  0x4a7484aa6ea6e483ULL,
  0x5cb0a9dcbd41fbd4ULL,
  0x76f988da831153b5ULL,
  0x983e5152ee66dfabULL,
  0xa831c66d2db43210ULL,
  0xb00327c898fb213fULL,
  0xbf597fc7beef0ee4ULL,
  0xc6e00bf33da88fc2ULL,
  0xd5a79147930aa725ULL,
  0x06ca6351e003826fULL,
  0x142929670a0e6e70ULL,
  0x27b70a8546d22ffcULL,
  0x2e1b21385c26c926ULL,
  0x4d2c6dfc5ac42aedULL,
  0x53380d139d95b3dfULL,
  0x650a73548baf63deULL,
  0x766a0abb3c77b2a8ULL,
  0x81c2c92e47edaee6ULL,
  0x92722c851482353bULL,
  0xa2bfe8a14cf10364ULL,
  0xa81a664bbc423001ULL,
  0xc24b8b70d0f89791ULL,
  0xc76c51a30654be30ULL,
  0xd192e819d6ef5218ULL,
  0xd69906245565a910ULL,
  0xf40e35855771202aULL,
  0x106aa07032bbd1b8ULL,
  0x19a4c116b8d2d0c8ULL,
  0x1e376c085141ab53ULL,
  0x2748774cdf8eeb99ULL,
  0x34b0bcb5e19b48a8ULL,
  0x391c0cb3c5c95a63ULL,
  0x4ed8aa4ae3418acbULL,
  0x5b9cca4f7763e373ULL,
  0x682e6ff3d6b2b8a3ULL,
  0x748f82ee5defb2fcULL,
  0x78a5636f43172f60ULL,
  0x84c87814a1f0ab72ULL,
  0x8cc702081a6439ecULL,
  0x90befffa23631e28ULL,
  0xa4506cebde82bde9ULL,
  0xbef9a3f7b2c67915ULL,
  0xc67178f2e372532bULL,
  0xca273eceea26619cULL,
  0xd186b8c721c0c207ULL,
  0xeada7dd6cde0eb1eULL,
  0xf57d4f7fee6ed178ULL,
  0x06f067aa72176fbaULL,
  0x0a637dc5a2c898a6ULL,
  0x113f9804bef90daeULL,
  0x1b710b35131c471bULL,
  0x28db77f523047d84ULL,
  0x32caab7b40c72493ULL,
  0x3c9ebe0a15c9bebcULL,
  0x431d67c49c100d4cULL,
  0x4cc5d4becb3e42b6ULL,
  0x597f299cfc657e2aULL,
  0x5fcb6fab3ad6faecULL,
  0x6c44198c4a475817ULL};
const uint64_t kSha512H0[8] = {
  0x6a09e667f3bcc908ULL,
  0xbb67ae8584caa73bULL,
  0x3c6ef372fe94f82bULL,
  0xa54ff53a5f1d36f1ULL,
  0x510e527fade682d1ULL,
  0x9b05688c2b3e6c1fULL,
  0x1f83d9abfb41bd6bULL,
  0x5be0cd19137e2179ULL};

#define FOR(i, n) for (i = 0; i < (n); ++i)

// ---------------------------------------------------------------- SHA-512
inline uint64_t rotr(uint64_t x, int k) { return (x >> k) | (x << (64 - k)); }

void sha512Block(uint64_t h[8], const uint8_t* p) {
  uint64_t w[80];
  for (int i = 0; i < 16; i++) {
    uint64_t v = 0;
    for (int b = 0; b < 8; b++) v = (v << 8) | p[i * 8 + b];
    w[i] = v;
  }
  for (int i = 16; i < 80; i++) {
    uint64_t s0 = rotr(w[i - 15], 1) ^ rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
    uint64_t s1 = rotr(w[i - 2], 19) ^ rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
  for (int i = 0; i < 80; i++) {
    uint64_t S1 = rotr(e, 14) ^ rotr(e, 18) ^ rotr(e, 41);
    uint64_t ch = (e & f) ^ (~e & g);
    uint64_t t1 = hh + S1 + ch + kSha512K[i] + w[i];
    uint64_t S0 = rotr(a, 28) ^ rotr(a, 34) ^ rotr(a, 39);
    uint64_t mj = (a & b) ^ (a & c) ^ (b & c);
    uint64_t t2 = S0 + mj;
    hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

// ---------------------------------------------------------------- field arithmetic mod 2^255-19
void gfSet(gf r, const gf a) { for (int i = 0; i < 16; i++) r[i] = a[i]; }

void car25519(gf o) {
  for (int i = 0; i < 16; i++) {
    o[i] += (1LL << 16);
    i64 c = o[i] >> 16;
    o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
    o[i] -= c * 65536;  // (multiply, not shift: c may be negative)
  }
}

void sel25519(gf p, gf q, int b) {
  i64 c = ~(static_cast<i64>(b) - 1);
  for (int i = 0; i < 16; i++) {
    i64 t = c & (p[i] ^ q[i]);
    p[i] ^= t;
    q[i] ^= t;
  }
}

void pack25519(uint8_t* o, const gf n) {
  gf m, t;
  for (int i = 0; i < 16; i++) t[i] = n[i];
  car25519(t); car25519(t); car25519(t);
  for (int j = 0; j < 2; j++) {
    m[0] = t[0] - 0xffed;
    for (int i = 1; i < 15; i++) {
      m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
      m[i - 1] &= 0xffff;
    }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    int b = static_cast<int>((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    sel25519(t, m, 1 - b);
  }
  for (int i = 0; i < 16; i++) {
    o[2 * i] = static_cast<uint8_t>(t[i] & 0xff);
    o[2 * i + 1] = static_cast<uint8_t>(t[i] >> 8);
  }
}

bool ctEqual32(const uint8_t* a, const uint8_t* b) {
  uint8_t d = 0;
  for (int i = 0; i < 32; i++) d |= a[i] ^ b[i];
  return d == 0;
}
bool neq25519(const gf a, const gf b) {
  uint8_t c[32], d[32];
  pack25519(c, a); pack25519(d, b);
  return !ctEqual32(c, d);
}
uint8_t par25519(const gf a) { uint8_t d[32]; pack25519(d, a); return d[0] & 1; }

void unpack25519(gf o, const uint8_t* n) {
  for (int i = 0; i < 16; i++) o[i] = n[2 * i] + (static_cast<i64>(n[2 * i + 1]) << 8);
  o[15] &= 0x7fff;
}

void gfAdd(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
void gfSub(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
void gfMul(gf o, const gf a, const gf b) {
  i64 t[31];
  for (int i = 0; i < 31; i++) t[i] = 0;
  for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
  for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
  for (int i = 0; i < 16; i++) o[i] = t[i];
  car25519(o); car25519(o);
}
void gfSq(gf o, const gf a) { gfMul(o, a, a); }

void inv25519(gf o, const gf in) {
  gf c;
  for (int a = 0; a < 16; a++) c[a] = in[a];
  for (int a = 253; a >= 0; a--) {
    gfSq(c, c);
    if (a != 2 && a != 4) gfMul(c, c, in);
  }
  for (int a = 0; a < 16; a++) o[a] = c[a];
}

void pow2523(gf o, const gf in) {
  gf c;
  for (int a = 0; a < 16; a++) c[a] = in[a];
  for (int a = 250; a >= 0; a--) {
    gfSq(c, c);
    if (a != 1) gfMul(c, c, in);
  }
  for (int a = 0; a < 16; a++) o[a] = c[a];
}

// ---------------------------------------------------------------- group operations (extended coordinates)
void pointAdd(gf p[4], gf q[4]) {
  gf a, b, c, d, t, e, f, g, h;
  gfSub(a, p[1], p[0]);
  gfSub(t, q[1], q[0]);
  gfMul(a, a, t);
  gfAdd(b, p[0], p[1]);
  gfAdd(t, q[0], q[1]);
  gfMul(b, b, t);
  gfMul(c, p[3], q[3]);
  gfMul(c, c, kD2);
  gfMul(d, p[2], q[2]);
  gfAdd(d, d, d);
  gfSub(e, b, a);
  gfSub(f, d, c);
  gfAdd(g, d, c);
  gfAdd(h, b, a);
  gfMul(p[0], e, f);
  gfMul(p[1], h, g);
  gfMul(p[2], g, f);
  gfMul(p[3], e, h);
}

void cswap(gf p[4], gf q[4], uint8_t b) { for (int i = 0; i < 4; i++) sel25519(p[i], q[i], b); }

void pointPack(uint8_t* r, gf p[4]) {
  gf tx, ty, zi;
  inv25519(zi, p[2]);
  gfMul(tx, p[0], zi);
  gfMul(ty, p[1], zi);
  pack25519(r, ty);
  r[31] ^= static_cast<uint8_t>(par25519(tx) << 7);
}

void scalarmult(gf p[4], gf q[4], const uint8_t* s) {
  gfSet(p[0], gf0); gfSet(p[1], gf1); gfSet(p[2], gf1); gfSet(p[3], gf0);
  for (int i = 255; i >= 0; --i) {
    uint8_t b = (s[i / 8] >> (i & 7)) & 1;
    cswap(p, q, b);
    pointAdd(q, p);
    pointAdd(p, p);
    cswap(p, q, b);
  }
}

void scalarbase(gf p[4], const uint8_t* s) {
  gf q[4];
  gfSet(q[0], kX); gfSet(q[1], kY); gfSet(q[2], gf1);
  gfMul(q[3], kX, kY);
  scalarmult(p, q, s);
}

// ---------------------------------------------------------------- scalars mod L
const uint8_t kL[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};

void modL(uint8_t* r, i64 x[64]) {
  i64 carry, i, j;
  for (i = 63; i >= 32; --i) {
    carry = 0;
    for (j = i - 32; j < i - 12; ++j) {
      x[j] += carry - 16 * x[i] * kL[j - (i - 32)];
      carry = (x[j] + 128) >> 8;
      x[j] -= carry * 256;
    }
    x[j] += carry;
    x[i] = 0;
  }
  carry = 0;
  FOR(j, 32) {
    x[j] += carry - (x[31] >> 4) * kL[j];
    carry = x[j] >> 8;
    x[j] &= 255;
  }
  FOR(j, 32) x[j] -= carry * kL[j];
  FOR(i, 32) {
    x[i + 1] += x[i] >> 8;
    r[i] = static_cast<uint8_t>(x[i] & 255);
  }
}

void reduce64(uint8_t* r) {  // 64-byte little-endian integer -> mod L in r[0..31], rest zeroed
  i64 x[64];
  for (int i = 0; i < 64; i++) x[i] = r[i];
  for (int i = 0; i < 64; i++) r[i] = 0;
  modL(r, x);
}

bool scalarCanonical(const uint8_t* s) {  // S < L (little-endian), per RFC 8032 section 5.1.7
  for (int i = 31; i >= 0; i--) {
    if (s[i] < kL[i]) return true;
    if (s[i] > kL[i]) return false;
  }
  return false;  // equal to L
}

bool unpackneg(gf r[4], const uint8_t p[32]) {
  gf t, chk, num, den, den2, den4, den6;
  gfSet(r[2], gf1);
  unpack25519(r[1], p);
  gfSq(num, r[1]);
  gfMul(den, num, kD);
  gfSub(num, num, r[2]);
  gfAdd(den, r[2], den);

  gfSq(den2, den);
  gfSq(den4, den2);
  gfMul(den6, den4, den2);
  gfMul(t, den6, num);
  gfMul(t, t, den);

  pow2523(t, t);
  gfMul(t, t, num);
  gfMul(t, t, den);
  gfMul(t, t, den);
  gfMul(r[0], t, den);

  gfSq(chk, r[0]);
  gfMul(chk, chk, den);
  if (neq25519(chk, num)) gfMul(r[0], r[0], kI);

  gfSq(chk, r[0]);
  gfMul(chk, chk, den);
  if (neq25519(chk, num)) return false;

  if (par25519(r[0]) == (p[31] >> 7)) gfSub(r[0], gf0, r[0]);
  gfMul(r[3], r[0], r[1]);
  return true;
}

}  // namespace

// ================================================================ public API
void sha512(const uint8_t* data, size_t n, uint8_t out[64]) {
  uint64_t h[8];
  for (int i = 0; i < 8; i++) h[i] = kSha512H0[i];
  size_t full = n / 128;
  for (size_t i = 0; i < full; i++) sha512Block(h, data + i * 128);
  uint8_t tail[256] = {0};
  size_t rem = n - full * 128;
  for (size_t i = 0; i < rem; i++) tail[i] = data[full * 128 + i];
  tail[rem] = 0x80;
  size_t tl = rem < 112 ? 128 : 256;
  uint64_t bits = static_cast<uint64_t>(n) * 8;
  for (int i = 0; i < 8; i++) tail[tl - 1 - i] = static_cast<uint8_t>(bits >> (8 * i));  // high 64 bits of length stay 0
  for (size_t off = 0; off < tl; off += 128) sha512Block(h, tail + off);
  for (int i = 0; i < 8; i++) for (int b = 0; b < 8; b++) out[i * 8 + b] = static_cast<uint8_t>(h[i] >> (56 - 8 * b));
}

void ed25519_pubkey(const uint8_t seed[32], uint8_t pk[32]) {
  uint8_t d[64];
  sha512(seed, 32, d);
  d[0] &= 248; d[31] &= 127; d[31] |= 64;
  gf p[4];
  scalarbase(p, d);
  pointPack(pk, p);
}

void ed25519_sign(uint8_t sig[64], const uint8_t* msg, size_t n, const uint8_t seed[32]) {
  uint8_t d[64], pk[32], r[64], h[64];
  sha512(seed, 32, d);
  d[0] &= 248; d[31] &= 127; d[31] |= 64;
  ed25519_pubkey(seed, pk);

  std::vector<uint8_t> buf(32 + n);
  for (int i = 0; i < 32; i++) buf[i] = d[32 + i];
  for (size_t i = 0; i < n; i++) buf[32 + i] = msg[i];
  sha512(buf.data(), buf.size(), r);
  reduce64(r);
  gf p[4];
  scalarbase(p, r);
  pointPack(sig, p);

  buf.assign(64 + n, 0);
  for (int i = 0; i < 32; i++) { buf[i] = sig[i]; buf[32 + i] = pk[i]; }
  for (size_t i = 0; i < n; i++) buf[64 + i] = msg[i];
  sha512(buf.data(), buf.size(), h);
  reduce64(h);

  i64 x[64], i, j;
  FOR(i, 64) x[i] = 0;
  FOR(i, 32) x[i] = r[i];
  FOR(i, 32) FOR(j, 32) x[i + j] += static_cast<i64>(h[i]) * static_cast<i64>(d[j]);
  modL(sig + 32, x);
}

bool ed25519_verify(const uint8_t sig[64], const uint8_t* msg, size_t n, const uint8_t pk[32]) {
  if (!scalarCanonical(sig + 32)) return false;
  gf p[4], q[4];
  if (!unpackneg(q, pk)) return false;

  std::vector<uint8_t> buf(64 + n);
  for (int i = 0; i < 32; i++) { buf[i] = sig[i]; buf[32 + i] = pk[i]; }
  for (size_t i = 0; i < n; i++) buf[64 + i] = msg[i];
  uint8_t h[64];
  sha512(buf.data(), buf.size(), h);
  reduce64(h);

  scalarmult(p, q, h);
  scalarbase(q, sig + 32);
  pointAdd(p, q);
  uint8_t t[32];
  pointPack(t, p);
  return ctEqual32(sig, t);
}

#undef FOR

}  // namespace cz
