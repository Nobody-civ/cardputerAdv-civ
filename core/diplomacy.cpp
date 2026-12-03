#include "diplomacy.h"
#include <algorithm>
#include <cmath>

namespace cz {

namespace {
const float kPrice[4] = {1.0f, 1.2f, 1.5f, 4.0f};  // food, wood, stone, metal
constexpr size_t kMaxPeers = 24;
constexpr int kMaxAllies = 3;

uint32_t since(uint32_t now, uint32_t then) { return now >= then ? now - then : 0; }  // clock-skew safe
uint16_t u16c(float v) { return v <= 0 ? 0 : (v >= 65535.f ? 65535 : static_cast<uint16_t>(v)); }
// 16-bit "float": 12-bit mantissa, 4-bit exponent. Exact below 4096, ~0.02% error above, max ~134M.
uint16_t encStat(float v) {
  if (v <= 0) return 0;
  uint32_t x = v >= 134000000.f ? 134000000u : static_cast<uint32_t>(v);
  int e = 0;
  while ((x >> e) >= 4096 && e < 15) e++;
  uint32_t m = x >> e;
  if (m > 4095) m = 4095;
  return static_cast<uint16_t>((e << 12) | m);
}
uint32_t decStat(uint16_t v) { return static_cast<uint32_t>(v & 0x0FFF) << (v >> 12); }
int16_t relClamp(int v) { return static_cast<int16_t>(v < -100 ? -100 : (v > 100 ? 100 : v)); }
}  // namespace

// ------------------------------------------------------------ helpers
Peer* Diplomacy::findMut(uint32_t id) {
  for (auto& p : peers) if (p.id == id) return &p;
  return nullptr;
}
const Peer* Diplomacy::find(uint32_t id) const {
  for (auto& p : peers) if (p.id == id) return &p;
  return nullptr;
}
int Diplomacy::allyCount() const {
  int n = 0;
  for (auto& p : peers) if (p.allied) n++;
  return n;
}
bool Diplomacy::inRange(const Peer& p, uint32_t nowS) const { return since(nowS, p.lastHeardS) <= t.presenceS; }
bool Diplomacy::threatened(uint32_t nowS) const { return lastRaidedS && since(nowS, lastRaidedS) < t.threatS; }

void Diplomacy::escrow(float out[RES_COUNT]) const {
  for (auto& p : peers) if (p.pendTradeId) out[p.pendGive] += p.pendGiveAmt;
}

void Diplomacy::send(uint8_t type, uint32_t dst, const std::vector<uint8_t>& payload) {
  outbox.push_back(encodeFrame(type, civ_.id, dst, payload));
}

void Diplomacy::sendBeacon() {
  ByteWriter w;
  w.fixedStr(civ_.name, 12);
  w.u8(static_cast<uint8_t>(civ_.eraIdx()));
  w.u16(encStat(civ_.popf));
  w.u16(encStat(civ_.attack()));
  w.u16(encStat(civ_.defense()));
  w.u64(civ_.techMask);
  w.u8(att ? att->beaconFlags() : 0);     // optional trailing flags (older builds ignore extra bytes)
  send(PKT_BEACON, 0, w.buf);
}

void Diplomacy::makeAlly(Peer& p) {
  p.allied = true;
  p.pendAlly = false;
  p.relation = relClamp(std::max<int>(p.relation, 50));
  log_.emitf(EventKind::Alliance, "Alliance formed with %s!", p.name.c_str());
}

// ------------------------------------------------------------ poll
void Diplomacy::reset() {
  peers.clear(); outbox.clear();
  shieldUntilS = lastRaidSentS = lastRaidedS = nextBeaconS = 0;
  nextId = 1;
}

void Diplomacy::poll(uint32_t nowS) {
  if (nowS >= nextBeaconS) {
    sendBeacon();
    int j = static_cast<int>(t.beaconIntervalS / 6);
    nextBeaconS = nowS + t.beaconIntervalS + (j ? rng_.irange(-j, j) : 0);
  }
  for (auto& p : peers) {
    if (p.pendTradeId && since(nowS, p.pendTradeS) > t.tradeTimeoutS) {  // no answer: refund escrow
      civ_.res[p.pendGive] += p.pendGiveAmt;
      p.pendTradeId = 0;
      p.lastTradeS = nowS;  // back off instead of re-spamming a silent peer
    }
    if (p.pendRaidId && since(nowS, p.pendRaidS) > t.raidTimeoutS) p.pendRaidId = 0;
    if (p.allied && since(nowS, p.lastHeardS) > t.allyLapseS) {
      p.allied = false;
      log_.emitf(EventKind::Info, "Your alliance with %s has lapsed", p.name.c_str());
    }
  }
  for (auto& p : peers) {
    if (!inRange(p, nowS)) continue;
    if (p.allied) shareTech(p, nowS);
    if (!civ_.pers.dark && !p.allied && p.relation >= 40 && p.encounters >= 3 && allyCount() < kMaxAllies &&
        since(nowS, p.lastProposeS) >= t.proposeEveryS) {
      p.lastProposeS = nowS;
      p.pendAlly = true;
      send(PKT_ALLY_PROPOSE, p.id, {});
    }
    planTrade(p, nowS);
    planRaid(p, nowS);
  }
}

// ------------------------------------------------------------ receive
void Diplomacy::onPacket(const uint8_t* d, size_t n, uint32_t nowS) {
  Frame f;
  if (!decodeFrame(d, n, f)) return;
  if (f.src == civ_.id) return;
  if (f.dst != 0 && f.dst != civ_.id) return;
  switch (f.type) {
    case PKT_BEACON: onBeacon(f, nowS); break;
    case PKT_ATTEST_CHALLENGE: case PKT_ATTEST_RESP: if (att) att->onPacket(f, nowS); break;
    case PKT_TRADE_OFFER: onTradeOffer(f, nowS); break;
    case PKT_TRADE_ACCEPT: onTradeAnswer(f, nowS, true); break;
    case PKT_TRADE_REJECT: onTradeAnswer(f, nowS, false); break;
    case PKT_RAID: onRaid(f, nowS); break;
    case PKT_RAID_RESULT: onRaidResult(f, nowS); break;
    case PKT_ALLY_PROPOSE: {
      Peer* p = findMut(f.src);
      if (p && !civ_.pers.dark && !p->allied && allyCount() < kMaxAllies && p->relation >= 30) {
        makeAlly(*p);
        send(PKT_ALLY_ACCEPT, p->id, {});
      }
      break;
    }
    case PKT_ALLY_ACCEPT: {
      Peer* p = findMut(f.src);
      if (p && p->pendAlly && !p->allied && allyCount() < kMaxAllies) makeAlly(*p);
      break;
    }
    case PKT_ALLY_BREAK: {
      Peer* p = findMut(f.src);
      if (p && p->allied) { p->allied = false; p->relation = 0; log_.emitf(EventKind::Info, "%s ended your alliance", p->name.c_str()); }
      break;
    }
    case PKT_CHAT: {
      // Payload: [sender name (12 bytes)][message text]
      if (f.payload.size() >= 13) {
        ByteReader r(f.payload.data(), f.payload.size());
        std::string sender = cleanName(r.fixedStr(12));
        std::string msg;
        while (r.remaining()) {
          char c = r.u8();
          if (c >= 32 && c < 127) msg += c;  // printable ASCII only
        }
        if (!sender.empty() && !msg.empty()) {
          log_.emitf(EventKind::Info, "[Chat] %s: %s", sender.c_str(), msg.c_str());
        }
      }
      break;
    }
  }
}

void Diplomacy::onBeacon(const Frame& f, uint32_t nowS) {
  ByteReader r(f.payload.data(), f.payload.size());
  std::string name = r.fixedStr(12);
  uint8_t era = r.u8();
  uint32_t pop = decStat(r.u16()), atk = decStat(r.u16()), def = decStat(r.u16());
  uint64_t mask = r.u64();
  uint8_t flags = r.remaining() ? r.u8() : 0;
  if (!r.ok() || name.empty() || era >= ERA_COUNT || (mask >> TECH_COUNT) != 0) return;

  Peer* p = findMut(f.src);
  bool isNew = (p == nullptr);
  if (isNew) {
    if (peers.size() >= kMaxPeers) {  // evict the stalest non-ally
      size_t victim = peers.size();
      for (size_t i = 0; i < peers.size(); i++)
        if (!peers[i].allied && (victim == peers.size() || peers[i].lastHeardS < peers[victim].lastHeardS)) victim = i;
      if (victim == peers.size()) return;  // all slots are allies
      peers.erase(peers.begin() + victim);
    }
    peers.emplace_back();
    p = &peers.back();
    p->id = f.src; p->firstMetS = nowS; p->lastEncounterS = nowS; p->encounters = 1; p->relation = 10;
  } else {
    int days = static_cast<int>(since(nowS, p->lastHeardS) / 86400);
    if (days > 0 && p->relation > 0) p->relation = relClamp(std::max(0, p->relation - days));  // memories fade
    if (since(nowS, p->lastEncounterS) >= t.encounterGapS) {
      p->encounters++;
      p->relation = relClamp(p->relation + 8);
      p->lastEncounterS = nowS;
      log_.emitf(EventKind::Info, "Met %s again (%d meetings)", name.c_str(), p->encounters);
    }
  }
  p->name = name; p->era = era; p->pop = pop; p->atk = atk; p->def = def; p->techMask = mask;
  p->lastHeardS = nowS;
  if (att && flags) att->onBeaconFlags(f.src, flags, nowS);
  if (isNew)
    log_.emitf(EventKind::Discovery, "New civilization: %s! %s, pop %u, %d/%d techs, ATK %u DEF %u",
               name.c_str(), eraName(era), pop, techCount(mask), TECH_COUNT, atk, def);
}

// ------------------------------------------------------------ trade
void Diplomacy::planTrade(Peer& p, uint32_t nowS) {
  if (civ_.pers.dark || p.relation < -20 || p.pendTradeId || since(nowS, p.lastTradeS) < t.tradeEveryS) return;
  float surplus[4], deficit[4];
  for (int r = 0; r < 4; r++) {
    float tg = civ_.target(r);
    surplus[r] = tg > 0 ? civ_.res[r] - 1.5f * tg : 0;
    deficit[r] = tg > 0 ? tg - civ_.res[r] : 0;
  }
  int give = 0, want = 0;
  for (int r = 1; r < 4; r++) { if (surplus[r] > surplus[give]) give = r; if (deficit[r] > deficit[want]) want = r; }
  if (surplus[give] < 5.f || deficit[want] < 5.f || give == want) return;

  float prem = 0.05f + 0.25f * civ_.pers.greed;  // greedy civs haggle harder
  float wantAmt = std::min(deficit[want], 150.f);
  float giveAmt = wantAmt * kPrice[want] / kPrice[give] / (1.f + prem);
  float maxGive = std::min(surplus[give] * 0.5f, 0.2f * civ_.res[give]);
  if (giveAmt > maxGive) { float s = maxGive / giveAmt; giveAmt = maxGive; wantAmt *= s; }
  uint16_t gi = u16c(std::floor(giveAmt)), wi = u16c(std::floor(wantAmt));
  if (gi < 3 || wi < 3 || civ_.res[give] < gi) return;

  p.pendTradeId = nextId++; if (!nextId) nextId = 1;
  if (!p.pendTradeId) p.pendTradeId = 1;
  p.pendTradeS = nowS; p.pendGive = give; p.pendWant = want; p.pendGiveAmt = gi; p.pendWantAmt = wi;
  civ_.res[give] -= gi;  // escrow
  ByteWriter w;
  w.u16(p.pendTradeId); w.u8(give); w.u16(gi); w.u8(want); w.u16(wi);
  send(PKT_TRADE_OFFER, p.id, w.buf);
}

void Diplomacy::onTradeOffer(const Frame& f, uint32_t nowS) {
  Peer* p = findMut(f.src);
  if (!p) return;  // must have heard its beacon first
  ByteReader r(f.payload.data(), f.payload.size());
  uint16_t id = r.u16(); uint8_t give = r.u8(); uint16_t gi = r.u16(); uint8_t want = r.u8(); uint16_t wi = r.u16();
  if (!r.ok()) return;
  ByteWriter ans; ans.u16(id);

  if (p->lastOfferId == id) {  // retransmission of an offer we already answered
    send(p->lastOfferAccepted ? PKT_TRADE_ACCEPT : PKT_TRADE_REJECT, p->id, ans.buf);
    return;
  }
  p->lastOfferId = id; p->lastOfferAccepted = false;

  bool ok = !civ_.pers.dark && p->relation >= -20 && give < 4 && want < 4 && give != want && gi > 0 && wi > 0 && gi <= 5000 && wi <= 5000;
  if (ok) {
    float prem = (wi * kPrice[want]) / (gi * kPrice[give]) - 1.f;
    float needGive = civ_.target(give);
    bool spare = civ_.res[want] - 0.6f * civ_.target(want) >= wi;
    bool useful = needGive > 0 && civ_.res[give] <= 1.3f * needGive;
    ok = prem <= 0.12f + (p->allied ? 0.2f : 0.f) && spare && useful;
  }
  if (!ok) { send(PKT_TRADE_REJECT, p->id, ans.buf); return; }

  civ_.res[want] -= wi;
  civ_.res[give] += gi;
  p->lastOfferAccepted = true;
  p->lastTradeS = nowS;
  p->relation = relClamp(p->relation + 5);
  log_.emitf(EventKind::Info, "Traded with %s: +%u %s, -%u %s", p->name.c_str(), gi, resName(give), wi, resName(want));
  send(PKT_TRADE_ACCEPT, p->id, ans.buf);
}

void Diplomacy::onTradeAnswer(const Frame& f, uint32_t nowS, bool accepted) {
  Peer* p = findMut(f.src);
  ByteReader r(f.payload.data(), f.payload.size());
  uint16_t id = r.u16();
  if (!p || !r.ok() || !p->pendTradeId || p->pendTradeId != id) return;
  if (accepted) {
    civ_.res[p->pendWant] += p->pendWantAmt;
    p->lastTradeS = nowS;
    p->relation = relClamp(p->relation + 5);
    log_.emitf(EventKind::Info, "Traded with %s: +%u %s, -%u %s", p->name.c_str(), p->pendWantAmt, resName(p->pendWant),
               p->pendGiveAmt, resName(p->pendGive));
  } else {
    civ_.res[p->pendGive] += p->pendGiveAmt;  // refund escrow
    p->lastTradeS = nowS;                     // back off before the next attempt
  }
  p->pendTradeId = 0;
}

// ------------------------------------------------------------ tech sharing
void Diplomacy::shareTech(Peer& p, uint32_t nowS) {
  if (since(nowS, p.lastShareS) < t.shareEveryS) return;
  p.lastShareS = nowS;
  for (int i = 0; i < TECH_COUNT; i++) {
    if (!hasTech(p.techMask, i) || !techAvailable(civ_.techMask, i)) continue;
    float cost = techCost(i) * B::SHARED_TECH_COST;
    if (civ_.res[KNOW] >= cost) { civ_.res[KNOW] -= cost; civ_.learnTech(i, log_, true); }
    return;  // cheapest candidate only; wait until affordable
  }
}

// ------------------------------------------------------------ raids
void Diplomacy::planRaid(Peer& p, uint32_t nowS) {
  if (!civ_.pers.dark || p.allied || p.pendRaidId) return;
  if (lastRaidSentS && since(nowS, lastRaidSentS) < t.raidCooldownS) return;
  if (civ_.soldiers() < 2.f || p.pop < 8) return;
  if (p.def > civ_.attack() * 0.9f) return;  // only hit targets that look weaker
  if (!rng_.chance(0.3f)) return;
  p.pendRaidId = nextId++; if (!nextId) nextId = 1;
  if (!p.pendRaidId) p.pendRaidId = 1;
  p.pendRaidS = nowS; lastRaidSentS = nowS;
  ByteWriter w;
  w.u16(p.pendRaidId); w.u16(encStat(civ_.attack())); w.u16(encStat(civ_.soldiers()));
  send(PKT_RAID, p.id, w.buf);
  log_.emitf(EventKind::Danger, "Your warriors march on %s!", p.name.c_str());
}

// The DEFENDER decides the outcome using its own numbers; the attacker's claims
// are clamped to what its beacon advertised. Losses are capped, and a shield
// stops repeated pile-ons.
void Diplomacy::onRaid(const Frame& f, uint32_t nowS) {
  Peer* p = findMut(f.src);
  if (!p) return;
  ByteReader r(f.payload.data(), f.payload.size());
  uint16_t id = r.u16();
  uint32_t claimed = decStat(r.u16()), soldiers = decStat(r.u16());
  if (!r.ok()) return;

  auto reply = [&](uint8_t status, const uint16_t loot[4], uint16_t losses) {
    ByteWriter w; w.u16(id); w.u8(status);
    for (int i = 0; i < 4; i++) w.u16(loot[i]);
    w.u16(losses);
    send(PKT_RAID_RESULT, p->id, w.buf);
  };
  const uint16_t none[4] = {0, 0, 0, 0};

  bool refused = nowS < shieldUntilS || (p->lastRaidFromS && since(nowS, p->lastRaidFromS) < t.raidPeerCooldownS);
  if (refused) { reply(0, none, 0); return; }

  float atk = std::min<float>(claimed, p->atk * 1.25f + 3.f);
  uint32_t sol = static_cast<uint32_t>(std::min<float>(static_cast<float>(soldiers), static_cast<float>(p->pop)));
  p->lastRaidFromS = nowS;
  p->relation = -100;
  if (p->allied) { p->allied = false; log_.emitf(EventKind::Danger, "%s betrayed your alliance!", p->name.c_str()); }
  shieldUntilS = nowS + t.raidShieldS;
  lastRaidedS = nowS;

  float ratio = atk / (civ_.defense() + 1.f);
  bool win = rng_.chance(std::pow(ratio, 3.f) / (1.f + std::pow(ratio, 3.f)));
  uint16_t loot[4] = {0, 0, 0, 0};
  uint16_t attackerLoss;
  if (win) {
    float total = 0, amt[4];
    for (int i = 0; i < 4; i++) { amt[i] = std::floor(civ_.res[i] * B::LOOT_FRACTION); total += amt[i]; }
    float carry = sol * B::LOOT_PER_SOLDIER * (1 + p->era);
    float scale = total > carry && total > 0 ? carry / total : 1.f;
    for (int i = 0; i < 4; i++) { loot[i] = u16c(std::floor(amt[i] * scale)); civ_.res[i] -= loot[i]; }
    civ_.popf = std::max(B::MIN_POP, civ_.popf - civ_.popf * rng_.range(0.03f, 0.08f));
    attackerLoss = u16c(std::ceil(sol * 0.02f));
    log_.emitf(EventKind::Danger, "Raiders from %s plundered us! -%u food -%u wood -%u stone -%u metal",
               p->name.c_str(), loot[0], loot[1], loot[2], loot[3]);
  } else {
    civ_.popf = std::max(B::MIN_POP, civ_.popf * 0.99f);
    attackerLoss = u16c(std::ceil(sol * 0.15f));
    log_.emitf(EventKind::Danger, "We repelled a raid from %s!", p->name.c_str());
  }
  reply(win ? 2 : 1, loot, attackerLoss);
}

void Diplomacy::onRaidResult(const Frame& f, uint32_t) {
  Peer* p = findMut(f.src);
  ByteReader r(f.payload.data(), f.payload.size());
  uint16_t id = r.u16(); uint8_t status = r.u8();
  uint16_t loot[4];
  for (int i = 0; i < 4; i++) loot[i] = r.u16();
  uint16_t losses = r.u16();
  if (!p || !r.ok() || !p->pendRaidId || p->pendRaidId != id) return;
  p->pendRaidId = 0;
  p->relation = -100;
  civ_.popf = std::max(B::MIN_POP, civ_.popf - losses);
  if (status == 2) {
    for (int i = 0; i < 4; i++) civ_.res[i] += loot[i];
    log_.emitf(EventKind::Milestone, "Raid on %s succeeded! +%u food +%u wood +%u stone +%u metal",
               p->name.c_str(), loot[0], loot[1], loot[2], loot[3]);
  } else if (status == 1) {
    log_.emitf(EventKind::Danger, "Raid on %s was repelled! Lost %u warriors", p->name.c_str(), losses);
  } else {
    log_.emitf(EventKind::Info, "%s turned your raiders away", p->name.c_str());
  }
}

// ------------------------------------------------------------ persistence
void Diplomacy::write(ByteWriter& w) const {
  w.u32(shieldUntilS); w.u32(lastRaidSentS); w.u32(lastRaidedS); w.u16(nextId);
  w.u32(dreadUntilS);
  w.u8(static_cast<uint8_t>(feuds.size()));
  for (const auto& f : feuds) {
    w.u32(f.id);
    w.u8(f.raids);
  }
  w.u8(static_cast<uint8_t>(peers.size()));
  for (auto& p : peers) {
    w.u32(p.id); w.fixedStr(p.name, 12); w.u8(p.era); w.u32(p.pop); w.u32(p.atk); w.u32(p.def); w.u64(p.techMask);
    w.u32(p.firstMetS); w.u32(p.lastHeardS); w.u32(p.lastEncounterS); w.u32(p.lastTradeS); w.u32(p.lastRaidFromS);
    w.u16(p.encounters); w.i16(p.relation); w.u8(p.allied);
  }
}

bool Diplomacy::read(ByteReader& r) {
  shieldUntilS = r.u32(); lastRaidSentS = r.u32(); lastRaidedS = r.u32(); nextId = r.u16();
  if (!nextId) nextId = 1;
  dreadUntilS = r.u32();
  {
    size_t nf = r.u8();
    feuds.clear();
    for (size_t i = 0; i < nf && r.ok(); i++) {
      Feud f;
      f.id = r.u32();
      f.raids = r.u8();
      feuds.push_back(f);
    }
  }
  size_t n = r.u8();
  if (n > kMaxPeers) return false;
  peers.clear();
  for (size_t i = 0; i < n; i++) {
    Peer p;
    p.id = r.u32(); p.name = r.fixedStr(12); p.era = r.u8(); p.pop = r.u32(); p.atk = r.u32(); p.def = r.u32(); p.techMask = r.u64();
    p.firstMetS = r.u32(); p.lastHeardS = r.u32(); p.lastEncounterS = r.u32(); p.lastTradeS = r.u32(); p.lastRaidFromS = r.u32();
    p.encounters = r.u16(); p.relation = r.i16(); p.allied = r.u8();
    peers.push_back(p);
  }
  nextBeaconS = 0;
  return r.ok();
}

}  // namespace cz
