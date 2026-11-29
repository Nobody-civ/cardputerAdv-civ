// Link framing for byte-stream radios (UART LoRa modules do not preserve packet boundaries):
//     [0xA5][len][frame bytes...]
// The receiver resyncs after noise or a half-sent frame by scanning for 0xA5 and accepting a
// candidate only if the inner frame's own magic/version/CRC16 check out.
#pragma once
#include <cstdint>
#include <vector>
#include "../core/protocol.h"

namespace cz {

constexpr uint8_t kLinkSync = 0xA5;

inline std::vector<uint8_t> linkEncode(const std::vector<uint8_t>& frame) {
  std::vector<uint8_t> out;
  out.reserve(frame.size() + 2);
  out.push_back(kLinkSync);
  out.push_back(static_cast<uint8_t>(frame.size()));
  out.insert(out.end(), frame.begin(), frame.end());
  return out;
}

class StreamDeframer {
 public:
  void feed(const uint8_t* d, size_t n, std::vector<std::vector<uint8_t>>& out) {
    buf_.insert(buf_.end(), d, d + n);
    for (;;) {
      size_t s = 0;
      while (s < buf_.size() && buf_[s] != kLinkSync) s++;
      if (s) { dropped_ += s; buf_.erase(buf_.begin(), buf_.begin() + s); }
      if (buf_.size() < 2) break;
      size_t len = buf_[1];
      if (len < 13 || len > PROTO_MAX_FRAME) { drop1(); continue; }
      if (buf_.size() < 2 + len) {
        if (!skipToCompleteFrame()) break;                    // wait for the rest, unless a later sync already holds a whole valid frame
        continue;
      }
      Frame f;
      if (decodeFrame(buf_.data() + 2, len, f)) {
        out.emplace_back(buf_.begin() + 2, buf_.begin() + 2 + len);
        buf_.erase(buf_.begin(), buf_.begin() + 2 + len);
      } else {
        drop1();                                              // false sync byte: try the next candidate
      }
    }
    if (buf_.size() > 512) { dropped_ += buf_.size() - 256; buf_.erase(buf_.begin(), buf_.end() - 256); }
  }
  size_t dropped() const { return dropped_; }
  void reset() { buf_.clear(); }

 private:
  // The current candidate is still incomplete; it may be a false sync. If a later sync byte already
  // starts a complete, CRC-valid frame, discard everything before it (a valid CRC16 + magic is strong proof).
  bool skipToCompleteFrame() {
    for (size_t p = 1; p + 2 <= buf_.size(); p++) {
      if (buf_[p] != kLinkSync) continue;
      size_t l = buf_[p + 1];
      if (l < 13 || l > PROTO_MAX_FRAME || p + 2 + l > buf_.size()) continue;
      Frame f;
      if (decodeFrame(buf_.data() + p + 2, l, f)) { dropped_ += p; buf_.erase(buf_.begin(), buf_.begin() + p); return true; }
    }
    return false;
  }
  void drop1() { buf_.erase(buf_.begin()); dropped_++; }
  std::vector<uint8_t> buf_;
  size_t dropped_ = 0;
};

}  // namespace cz
