#include "seal.h"
#include <cstring>
#include "bytes.h"
#include "ed25519.h"

namespace cz {
namespace {
void keys(const uint8_t secret[32], uint8_t enc[32], uint8_t mac[32]) {
  uint8_t in[7 + 32] = {'C', 'Z', 'S', 'E', 'A', 'L', '1'}; std::memcpy(in + 7, secret, 32);
  uint8_t h[64]; sha512(in, sizeof in, h);
  std::memcpy(enc, h, 32); std::memcpy(mac, h + 32, 32);
}
void stream(const uint8_t enc[32], uint8_t* data, size_t n) {
  for (size_t off = 0, ctr = 0; off < n; off += 64, ctr++) {
    uint8_t in[36]; std::memcpy(in, enc, 32);
    in[32] = static_cast<uint8_t>(ctr); in[33] = static_cast<uint8_t>(ctr >> 8); in[34] = in[35] = 0;
    uint8_t ks[64]; sha512(in, sizeof in, ks);
    for (size_t i = 0; i < 64 && off + i < n; i++) data[off + i] ^= ks[i];
  }
}
void tag(const uint8_t mac[32], const uint8_t* ct, size_t n, uint8_t out[16]) {
  std::vector<uint8_t> m(mac, mac + 32); m.insert(m.end(), ct, ct + n);
  uint8_t h[64]; sha512(m.data(), m.size(), h); std::memcpy(out, h, 16);
}
}  // namespace

std::vector<uint8_t> sealBlob(const std::vector<uint8_t>& plain, const uint8_t secret[32]) {
  uint8_t enc[32], mac[32]; keys(secret, enc, mac);
  std::vector<uint8_t> ct = plain; stream(enc, ct.data(), ct.size());
  uint8_t t[16]; tag(mac, ct.data(), ct.size(), t);
  std::vector<uint8_t> out = {'C', 'Z', 'S', '1', static_cast<uint8_t>(ct.size() & 0xFF), static_cast<uint8_t>(ct.size() >> 8)};
  out.insert(out.end(), ct.begin(), ct.end()); out.insert(out.end(), t, t + 16);
  return out;
}

bool unsealBlob(const uint8_t* b, size_t n, const uint8_t secret[32], std::vector<uint8_t>& plain) {
  if (n < 22 || std::memcmp(b, "CZS1", 4) != 0) return false;
  size_t len = b[4] | (b[5] << 8);
  if (n != 6 + len + 16) return false;
  uint8_t enc[32], mac[32]; keys(secret, enc, mac);
  uint8_t t[16]; tag(mac, b + 6, len, t);
  uint8_t diff = 0; for (int i = 0; i < 16; i++) diff |= t[i] ^ b[6 + len + i];
  if (diff) return false;
  plain.assign(b + 6, b + 6 + len); stream(enc, plain.data(), plain.size());
  return true;
}

std::vector<uint8_t> packSealedEra(const SealedEra& e) {
  ByteWriter w;
  auto str = [&](const std::string& s) { w.u8(static_cast<uint8_t>(s.size())); for (char c : s) w.u8(static_cast<uint8_t>(c)); };
  str(e.name); str(e.year);
  w.u8(static_cast<uint8_t>(e.lines.size())); for (auto& l : e.lines) str(l);
  w.u16(static_cast<uint16_t>(e.script.size())); w.buf.insert(w.buf.end(), e.script.begin(), e.script.end());
  return w.buf;
}

bool parseSealedEra(const std::vector<uint8_t>& p, SealedEra& out) {
  ByteReader r(p.data(), p.size());
  auto str = [&]() { std::string s; size_t n = r.u8(); for (size_t i = 0; i < n && r.ok(); i++) s += static_cast<char>(r.u8()); return s; };
  SealedEra e;
  e.name = str(); e.year = str();
  size_t nl = r.u8(); for (size_t i = 0; i < nl && r.ok(); i++) e.lines.push_back(str());
  size_t sl = r.u16(); for (size_t i = 0; i < sl && r.ok(); i++) e.script.push_back(r.u8());
  if (!r.ok() || e.name.empty()) return false;
  out = e; out.active = true;
  return true;
}

}  // namespace cz
