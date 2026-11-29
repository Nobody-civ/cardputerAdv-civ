#include "ble_frag.h"
#include <cstring>

namespace cz {

std::vector<std::vector<uint8_t>> bleSplit(const std::vector<uint8_t>& frame, uint8_t seq) {
  std::vector<std::vector<uint8_t>> out;
  if (frame.empty() || frame.size() > kBleChunkData * kBleMaxChunks) return out;
  size_t total = (frame.size() + kBleChunkData - 1) / kBleChunkData;
  for (size_t i = 0; i < total; i++) {
    size_t off = i * kBleChunkData, len = frame.size() - off < kBleChunkData ? frame.size() - off : kBleChunkData;
    std::vector<uint8_t> c;
    c.push_back(kBleTag);
    c.push_back(seq);
    c.push_back(static_cast<uint8_t>((i << 4) | total));
    c.insert(c.end(), frame.begin() + off, frame.begin() + off + len);
    out.push_back(std::move(c));
  }
  return out;
}

void BleReassembler::clear() { for (auto& s : slots_) s.used = false; }

bool BleReassembler::feed(uint64_t sender, const uint8_t* c, size_t n, uint32_t now, std::vector<uint8_t>& out) {
  if (n < 4 || c[0] != kBleTag) return false;
  uint8_t seq = c[1], idx = c[2] >> 4, total = c[2] & 0x0F;
  size_t dl = n - 3;
  if (total == 0 || total > kBleMaxChunks || idx >= total || dl == 0 || dl > kBleChunkData) return false;
  if (idx + 1 < total && dl != kBleChunkData) return false;           // only the last chunk may be short

  Slot* s = nullptr;
  Slot* oldest = &slots_[0];
  for (auto& x : slots_) {
    if (x.used && x.sender == sender) { s = &x; break; }
    if (!x.used) { if (oldest->used) oldest = &x; }
    else if (oldest->used && x.lastMs < oldest->lastMs) oldest = &x;
  }
  if (!s) { s = oldest; *s = Slot(); s->used = true; s->sender = sender; }

  if (s->haveDone && s->doneSeq == seq && now - s->doneMs < repeatWindowMs) return false;
  if (s->mask == 0 || s->seq != seq || s->total != total || now - s->lastMs > partialTimeoutMs) {
    s->mask = 0; s->seq = seq; s->total = total;
  }
  s->lastMs = now;
  if (!(s->mask & (1u << idx))) {
    std::memcpy(s->data[idx], c + 3, dl);
    s->len[idx] = static_cast<uint8_t>(dl);
    s->mask |= static_cast<uint8_t>(1u << idx);
  }
  if (s->mask != ((1u << total) - 1)) return false;

  out.clear();
  for (uint8_t i = 0; i < total; i++) out.insert(out.end(), s->data[i], s->data[i] + s->len[i]);
  s->mask = 0;
  s->haveDone = true; s->doneSeq = seq; s->doneMs = now;
  return true;
}

}  // namespace cz
