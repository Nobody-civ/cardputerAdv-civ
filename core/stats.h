#pragma once
#include "bytes.h"

namespace cz {

class Stats {
 public:
  uint32_t turns = 0;
  uint32_t techs = 0;
  uint32_t population = 0;
  uint32_t alliances = 0;
  uint32_t trades = 0;
  uint32_t raidsWon = 0;
  uint32_t raidsLost = 0;
  uint32_t defended = 0;
  uint32_t plundered = 0;
  uint32_t civsMet = 0;
  uint32_t converted = 0;
  uint32_t fled = 0;
  uint32_t dread = 0;
  uint32_t chronicle = 0;
  uint32_t wonders = 0;
  uint32_t rivals = 0;
  uint32_t meetings = 0;
  uint32_t peakPop = 0;
  
  void write(ByteWriter& w) const {
    w.u32(turns); w.u32(techs); w.u32(population); w.u32(alliances);
    w.u32(trades); w.u32(raidsWon); w.u32(raidsLost); w.u32(defended);
    w.u32(plundered); w.u32(civsMet); w.u32(converted); w.u32(fled);
    w.u32(dread); w.u32(chronicle); w.u32(wonders); w.u32(rivals); w.u32(meetings); w.u32(peakPop);
  }
  void read(ByteReader& r) {
    turns = r.u32(); techs = r.u32(); population = r.u32(); alliances = r.u32();
    trades = r.u32(); raidsWon = r.u32(); raidsLost = r.u32(); defended = r.u32();
    plundered = r.u32(); civsMet = r.u32(); converted = r.u32(); fled = r.u32();
    dread = r.u32(); chronicle = r.u32(); wonders = r.u32(); rivals = r.u32(); meetings = r.u32(); peakPop = r.u32();
  }
};

}  // namespace cz