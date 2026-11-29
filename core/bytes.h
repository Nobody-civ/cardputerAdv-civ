// Little-endian byte (de)serialisation + checksums. No dependencies.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cz {

class ByteWriter {
 public:
  std::vector<uint8_t> buf;
  void u8(uint8_t v) { buf.push_back(v); }
  void u16(uint16_t v) { u8(v & 0xFF); u8(v >> 8); }
  void u32(uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); }
  void i16(int16_t v) { u16(static_cast<uint16_t>(v)); }
  void u64(uint64_t v) { u32(static_cast<uint32_t>(v & 0xFFFFFFFFu)); u32(static_cast<uint32_t>(v >> 32)); }
  void f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); }
  void fixedStr(const std::string& s, size_t n) {
    for (size_t i = 0; i < n; i++) u8(i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
  }
};

class ByteReader {
 public:
  ByteReader(const uint8_t* d, size_t n) : d_(d), n_(n) {}
  bool ok() const { return ok_; }
  size_t remaining() const { return n_ - p_; }
  uint8_t u8() { if (p_ + 1 > n_) { ok_ = false; return 0; } return d_[p_++]; }
  uint16_t u16() { uint16_t a = u8(); uint16_t b = u8(); return static_cast<uint16_t>(a | (b << 8)); }
  uint32_t u32() { uint32_t a = u16(); uint32_t b = u16(); return a | (b << 16); }
  int16_t i16() { return static_cast<int16_t>(u16()); }
  uint64_t u64() { uint64_t a = u32(); uint64_t b = u32(); return a | (b << 32); }
  float f32() { uint32_t v = u32(); float f; std::memcpy(&f, &v, 4); return f; }
  std::string fixedStr(size_t n) {
    std::string s;
    for (size_t i = 0; i < n; i++) { uint8_t c = u8(); if (c) s.push_back(static_cast<char>(c)); }
    return s;
  }
 private:
  const uint8_t* d_;
  size_t n_, p_ = 0;
  bool ok_ = true;
};

inline uint16_t crc16(const uint8_t* d, size_t n) {  // CRC-16/CCITT-FALSE
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= static_cast<uint16_t>(d[i]) << 8;
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? static_cast<uint16_t>((c << 1) ^ 0x1021) : static_cast<uint16_t>(c << 1);
  }
  return c;
}

inline uint32_t crc32(const uint8_t* d, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
  }
  return ~c;
}

}  // namespace cz
