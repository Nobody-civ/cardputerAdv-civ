// Bluetooth 4.2 legacy advertising carries at most 31 bytes. Without flags, a manufacturer-specific
// AD structure leaves 27 bytes of payload. A game frame (<= 64 B) is split into chunks:
//
//   chunk = [0xC7 tag][seq][ (idx<<4) | total ][up to 24 data bytes]
//
// and each chunk is advertised in turn (repeated a few times, because scanners miss packets).
// Receivers reassemble per advertiser address. All chunks but the last carry exactly 24 bytes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cz {

constexpr uint8_t kBleTag = 0xC7;
constexpr size_t kBleChunkData = 24;
constexpr size_t kBleMaxChunks = 4;

// Empty result if the frame is empty or too large.
std::vector<std::vector<uint8_t>> bleSplit(const std::vector<uint8_t>& frame, uint8_t seq);

class BleReassembler {
 public:
  // True when `out` now holds a newly completed frame. Repeats of an already-delivered frame return false.
  bool feed(uint64_t sender, const uint8_t* chunk, size_t n, uint32_t nowMs, std::vector<uint8_t>& out);
  void clear();

  uint32_t partialTimeoutMs = 3000;   // an incomplete frame older than this is abandoned
  uint32_t repeatWindowMs = 5000;     // ignore re-sends of a completed (sender, seq) for this long

 private:
  struct Slot {
    bool used = false;
    uint64_t sender = 0;
    uint8_t seq = 0, total = 0, mask = 0;
    uint8_t len[kBleMaxChunks] = {0};
    uint8_t data[kBleMaxChunks][kBleChunkData];
    uint32_t lastMs = 0;
    bool haveDone = false;
    uint8_t doneSeq = 0;
    uint32_t doneMs = 0;
  };
  static constexpr size_t kSlots = 32;
  Slot slots_[kSlots];
};

}  // namespace cz
