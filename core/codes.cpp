#include "codes.h"
#include <cstring>
#include "code_table.h"
#include "ed25519.h"

namespace cz {
namespace {
const char kAlpha[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
int alphaIdx(char c) { const char* p = std::strchr(kAlpha, c); return (p && c) ? static_cast<int>(p - kAlpha) : -1; }
}  // namespace

std::string normalizeCode(const std::string& raw) {
  std::string out;
  for (char ch : raw) {
    if (ch == ' ' || ch == '-' || ch == '\t' || ch == '\n' || ch == '\r') continue;
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
    if (ch == 'O') ch = '0'; else if (ch == 'I' || ch == 'L') ch = '1';
    if (alphaIdx(ch) < 0) return "";
    out += ch;
  }
  return out;
}

void codeHash(const std::string& norm, uint8_t out[8]) {
  std::string m = std::string("CZCODE1") + '\0' + norm;
  uint8_t h[64];
  sha512(reinterpret_cast<const uint8_t*>(m.data()), m.size(), h);
  std::memcpy(out, h, 8);
}

const CodeDef* CodeBook::find(const uint8_t hash[8]) const {
  uint8_t diff = 0; const CodeDef* hit = nullptr;               // scan everything: no early exit on a match
  for (const CodeDef& d : defs) { uint8_t x = 0; for (int i = 0; i < 8; i++) x |= d.hash[i] ^ hash[i]; if (x == 0 && d.kind != CodeKind::None) hit = &d; diff |= x; }
  (void)diff;
  return hit;
}

void CodeBook::add(const std::string& code, CodeKind kind, uint8_t arg, uint32_t amount) {
  CodeDef d{}; codeHash(normalizeCode(code), d.hash); d.kind = kind; d.arg = arg; d.amount = amount; defs.push_back(d);
}

const CodeBook& CodeBook::builtin() {
  static CodeBook b = [] { CodeBook x; for (size_t i = 0; i < kCodeTableCount; i++) x.defs.push_back(kCodeTable[i]); return x; }();
  return b;
}

std::string base32Encode(const uint8_t* d, size_t n) {
  std::string out; uint32_t acc = 0; int bits = 0;
  for (size_t i = 0; i < n; i++) { acc = (acc << 8) | d[i]; bits += 8; while (bits >= 5) { out += kAlpha[(acc >> (bits - 5)) & 31]; bits -= 5; } }
  if (bits) out += kAlpha[(acc << (5 - bits)) & 31];
  return out;
}

bool base32Decode(const std::string& s, uint8_t* out, size_t n) {
  if (s.size() != (n * 8 + 4) / 5) return false;
  uint32_t acc = 0; int bits = 0; size_t o = 0;
  for (char c : s) {
    int v = alphaIdx(c); if (v < 0) return false;
    acc = (acc << 5) | static_cast<uint32_t>(v); bits += 5;
    if (bits >= 8) { if (o < n) out[o++] = static_cast<uint8_t>((acc >> (bits - 8)) & 0xFF); bits -= 8; }
  }
  return o == n;
}

}  // namespace cz
