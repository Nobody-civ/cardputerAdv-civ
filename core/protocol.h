// Over-the-air frame format. Transport-agnostic: the radio driver just moves
// these byte blobs (<= 64 bytes, comfortably inside a LoRa payload).
//
//  [0]   magic 0xC7      [1] version   [2] type
//  [3..6]  src civ id    [7..10] dst civ id (0 = broadcast)
//  [11..n-3] payload     [n-2..n-1] CRC16 of everything before it
//
// SECURITY NOTE (v1): frames are integrity-checked (CRC) but not authenticated,
// so a hostile device could impersonate a civ id. Game effects are bounded to
// limit damage (loot caps, shields, cooldowns). Signed beacons are a later step.
#pragma once
#include <cstdint>
#include <vector>
#include "bytes.h"

namespace cz {

constexpr uint8_t PROTO_MAGIC = 0xC7;
constexpr uint8_t PROTO_VERSION = 2;  // v2: 64-bit tech mask in beacons
constexpr size_t PROTO_MAX_FRAME = 64;

enum PktType : uint8_t {
  PKT_BEACON = 1, PKT_TRADE_OFFER, PKT_TRADE_ACCEPT, PKT_TRADE_REJECT,
  PKT_RAID, PKT_RAID_RESULT, PKT_ALLY_PROPOSE, PKT_ALLY_ACCEPT, PKT_ALLY_BREAK,
  PKT_ATTEST_CHALLENGE, PKT_ATTEST_RESP, PKT_CHAT
};

struct Frame {
  uint8_t type = 0;
  uint32_t src = 0, dst = 0;
  std::vector<uint8_t> payload;
};

inline std::vector<uint8_t> encodeFrame(uint8_t type, uint32_t src, uint32_t dst, const std::vector<uint8_t>& payload) {
  ByteWriter w;
  w.u8(PROTO_MAGIC); w.u8(PROTO_VERSION); w.u8(type); w.u32(src); w.u32(dst);
  w.buf.insert(w.buf.end(), payload.begin(), payload.end());
  w.u16(crc16(w.buf.data(), w.buf.size()));
  return w.buf;
}

inline bool decodeFrame(const uint8_t* d, size_t n, Frame& f) {
  if (n < 13 || n > PROTO_MAX_FRAME) return false;
  if (d[0] != PROTO_MAGIC || d[1] != PROTO_VERSION) return false;
  uint16_t want = static_cast<uint16_t>(d[n - 2] | (d[n - 1] << 8));
  if (crc16(d, n - 2) != want) return false;
  ByteReader r(d + 2, 9);
  f.type = r.u8(); f.src = r.u32(); f.dst = r.u32();
  f.payload.assign(d + 11, d + n - 2);
  return f.src != 0;
}

}  // namespace cz
