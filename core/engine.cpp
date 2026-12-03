#include "engine.h"
#include <cmath>
#include <cstdio>
#include <unistd.h>
#include <cstring>
#include "attest_key.h"
#include "ed25519.h"
#include "sealed_blob.h"
#include "sealed_blob_warmind.h"
#include "sealed_blob_omega.h"
#include "update.h"

namespace cz {

namespace {
constexpr uint8_t kSaveVersion = 2;  // v2: 64-bit tech mask
}

Engine::Engine(uint32_t seed) : rng(seed), civ(Civilization::create(rng)), dip(civ, rng, log), attest(rng, log) {
  std::memcpy(attest.pub, kAttestPub, 32);
  if (kSealedBlobLen > 0) sealedBlob.assign(kSealedBlob, kSealedBlob + kSealedBlobLen);
  if (kSealedBlobWarmindLen > 0) sealedBlobWarmind.assign(kSealedBlobWarmind, kSealedBlobWarmind + kSealedBlobWarmindLen);
  if (kSealedBlobOmegaLen > 0) sealedBlobOmega.assign(kSealedBlobOmega, kSealedBlobOmega + kSealedBlobOmegaLen);
  chronicleAdd("A people awoke in the Stone Age");
  dip.att = &attest;
  chat.send = [this](uint8_t type, uint32_t dst, const std::vector<uint8_t>& pl) { dip.sendRaw(type, dst, pl); };
  chat.selfId = [this]() { return civ.id; };
  chat.nameOf = [this](uint32_t id) { const Peer* p = dip.find(id); return p ? p->name : std::string(); };
  attest.send = [this](uint8_t type, uint32_t dst, const std::vector<uint8_t>& pl) { dip.sendRaw(type, dst, pl); };
  attest.selfId = [this]() { return civ.id; };
  attest.onGift = [this](uint32_t fromId, uint32_t nowS) {
    // Developer gift received - apply research bonus
    civ.res[KNOW] += civ.eraIdx() * 100;
    log.emitf(EventKind::Milestone, "Developer gift received! Research bonus.");
  };
  attest.canReceive = [this]() { return form != 3 && !sealedEra.active; };
}

void Engine::chronicleAdd(const std::string& text) {
  chronicle.push_back({civ.year(), text.substr(0, 60)});
  while (chronicle.size() > kChronicleMax) chronicle.pop_front();
}

void Engine::redDawn(uint32_t nowS) {
  if (nowS < dip.dreadUntilS) return;                 // already under Dread
  dip.dreadUntilS = nowS + kDreadS;
  log.emitf(EventKind::Danger, "RED DAWN! The Warmind has found you. A red comet burns across the sky.");
  chronicleAdd("Red Dawn: the Warmind found us");
}

// Big moments that come from counters and eras rather than a single event.
void Engine::watchMilestones() {
  int e = civ.eraIdx();
  if (lastEra_ >= 0 && e > lastEra_) chronicleAdd(std::string("Entered the ") + eraName(e));
  lastEra_ = e;
  if (stats.civsMet >= 1 && prev_.civsMet == 0) chronicleAdd("Met another people");
  if (stats.alliances >= 1 && prev_.alliances == 0) chronicleAdd("Our first alliance");
  if (stats.raidsWon >= 1 && prev_.raidsWon == 0) chronicleAdd("Our first raid succeeded");
  if (stats.defended >= 1 && prev_.defended == 0) chronicleAdd("We repelled our first raid");
  if (stats.plundered >= 1 && prev_.plundered == 0) chronicleAdd("Raiders plundered us for the first time");
  prev_ = {stats.alliances, stats.raidsWon, stats.defended, stats.plundered, stats.civsMet};
  claimMilestones(false);
}

void Engine::joinCollective(uint8_t f) {
  form = f; member = true; wonders = (1u << ERA_COUNT) - 1u;
  civ.techMask = (1ull << TECH_COUNT) - 1ull; civ.targetTech = -1; civ.atThreshold = true; civ.starving = false;
  civ.popf = std::max(civ.popf, f == 3 ? 5.0e6f : 1.0e6f);
  civ.pers = Personality{0.f, 0.f, false};
  if (f == 1) { log.emitf(EventKind::Milestone, "%s has become part of the Singularity!", civ.name.c_str()); chronicleAdd("Joined the Singularity"); }
  else if (f == 2) { log.emitf(EventKind::Milestone, "%s has become the Warmind!", civ.name.c_str()); chronicleAdd("Became the Warmind"); }
  else { log.emitf(EventKind::Milestone, "The Warmind and the Singularity are one. %s is Omega!", civ.name.c_str()); chronicleAdd("Warmind and Singularity merged into Omega"); }
}

// A warlike people that meets one of the Singularities runs in terror instead of fighting.
void Engine::fleeInTerror(uint32_t nowS) {
  if (lastFearS_ && nowS >= lastFearS_ && nowS - lastFearS_ < 24 * 3600) return;   // once a day at most
  lastFearS_ = nowS ? nowS : 1;
  stats.fled++;
  float fallen = civ.soldiers() * 0.25f;          // a quarter of the warriors scatter and are lost
  civ.popf = std::max(B::MIN_POP, civ.popf - fallen - civ.popf * 0.05f);
  dip.dreadUntilS = nowS + 12 * 3600;              // no raids for half a day
  log.emitf(EventKind::Danger, "Your warriors fled in terror from the Singularity! -%d people", static_cast<int>(fallen + 0.5f));
}

// A proven visitor shares knowledge: a large one-off research bonus.
void Engine::shareKnowledge() {
  civ.giftTechs(rng, log, 4);
  civ.res[KNOW] += 800.f + civ.res[KNOW] * 0.5f;
  log.emitf(EventKind::Milestone, "A mysterious visitor shared great knowledge with your people!");
}

// Who becomes what when a Singularity-kind entity (1 Singularity, 2 Warmind, 3 Omega) is met:
//  - the Warmind and the Singularity merge into Omega (the only way to become Omega, apart from the developer's code);
//  - a people at the Pre-Singularity phase joins: warlike ones become the Warmind, peaceful ones the Singularity
//    (a peaceful people is not swayed by the Warmind);
//  - an earlier warlike people flees in terror of ANY of them; an earlier peaceful one is taught by a proven visitor.
// Developer devices (secret era) are never changed, and Omega is final.
void Engine::onEntity(uint8_t ef, bool verified, uint32_t nowS) {
  if (ef < 1 || ef > 3 || sealedEra.active || form == 3) return;
  const uint8_t before = form;
  onEntityInner(ef, verified, nowS);
  if (ef == 2 && before == 0 && form == 0) redDawn(nowS);       // any ordinary people that meets a Warmind (and is not converted by it)
}

void Engine::onEntityInner(uint8_t ef, bool verified, uint32_t nowS) {
  if ((form == 1 && ef == 2) || (form == 2 && ef == 1)) { mergedFrom_ = form; mergeUntilS_ = nowS + 1800; joinCollective(3); return; }
  if (form != 0) return;
  if (civ.eraIdx() >= ERA_COUNT - 1) {
    if (civ.pers.dark) joinCollective(2);
    else if (ef != 2) joinCollective(1);
    return;
  }
  if (civ.pers.dark) fleeInTerror(nowS);
  else if (verified && ef != 2) shareKnowledge();
}

bool Engine::activateSecret(const uint8_t seed[32], bool fresh) {
  uint8_t pk[32]; ed25519_pubkey(seed, pk);
  // Check against all sealed blobs to find matching role
  int role = 0;
  if (sealedBlob.size() > 0) {
    uint8_t diff = 0; for (int i = 0; i < 32; i++) diff |= pk[i] ^ kAttestPub[i];
    if (!diff) role = 1;
  }
  if (role == 0 && sealedBlobWarmind.size() > 0) {
    uint8_t diff = 0; for (int i = 0; i < 32; i++) diff |= pk[i] ^ kAttestPub[i];
    if (!diff) role = 2;
  }
  if (role == 0 && sealedBlobOmega.size() > 0) {
    uint8_t diff = 0; for (int i = 0; i < 32; i++) diff |= pk[i] ^ kAttestPub[i];
    if (!diff) role = 3;
  }
  if (!role) return false;
  const std::vector<uint8_t>& blob = role == 2 ? sealedBlobWarmind : role == 3 ? sealedBlobOmega : sealedBlob;
  if (blob.empty()) return false;
  std::vector<uint8_t> plain; SealedEra e;
  if (!unsealBlob(blob.data(), blob.size(), seed, plain) || !parseSealedEra(plain, e)) return false;
  if (sealedEra.active) fresh = true;      // switching to another developer era
  sealedEra = e;
  attest.signer = true; attest.role = static_cast<uint8_t>(role); std::memcpy(attest.seed, seed, 32);
  if (fresh) {                                    // first activation
    civ.techMask = (1ull << TECH_COUNT) - 1ull; civ.targetTech = -1; civ.atThreshold = true;
    civ.popf = 2.0e6f; civ.starving = false; civ.droughtLeft = 0; civ.pers = Personality{0.f, 0.f, false};
    for (int r = 0; r < RES_COUNT; r++) civ.res[r] = 1.0e6f;
    for (auto& l : e.lines) log.emit(EventKind::Milestone, l);
  }
  return true;
}

bool Engine::redeemCode(const std::string& raw, uint32_t nowS, std::string& msg) {
  if (nowS < codeLockUntilS_) { msg = "Too many tries. Wait " + std::to_string((codeLockUntilS_ - nowS + 59) / 60) + " min."; return false; }
  std::string norm = normalizeCode(raw);
  bool ok = false;
  if (norm.size() == 52) {
    uint8_t seed[32];
    if (base32Decode(norm, seed, 32)) { ok = activateSecret(seed, !sealedEra.active); std::memset(seed, 0, sizeof seed); }
    if (ok) msg = "Code accepted.";
  } else if (norm.size() == 16) {
    uint8_t h[8]; codeHash(norm, h);
    const CodeDef* d = codeBook ? codeBook->find(h) : nullptr;
    if (d) {
      uint64_t key = 0; for (int i = 0; i < 8; i++) key |= static_cast<uint64_t>(h[i]) << (8 * i);
      for (uint64_t u : redeemed_) if (u == key) { msg = "That code has already been used."; return false; }
      char b[96];
      switch (d->kind) {
        case CodeKind::Resources: { int r = d->arg < RES_COUNT ? d->arg : 0; civ.res[r] += static_cast<float>(d->amount); std::snprintf(b, sizeof b, "Code accepted: +%u %s", d->amount, resName(r)); break; }
        case CodeKind::Knowledge: civ.res[KNOW] += static_cast<float>(d->amount); std::snprintf(b, sizeof b, "Code accepted: +%u knowledge", d->amount); break;
        case CodeKind::Population: civ.popf = std::min(civ.popf + static_cast<float>(d->amount), std::max(civ.popf, civ.popCap() * 1.5f)); std::snprintf(b, sizeof b, "Code accepted: +%u people", d->amount); break;
        case CodeKind::Techs: { int n = civ.giftTechs(rng, log, static_cast<int>(d->amount)); std::snprintf(b, sizeof b, "Code accepted: %d new technologies", n); break; }
        default: std::snprintf(b, sizeof b, "Code accepted."); break;
      }
      if (redeemed_.size() >= 64) redeemed_.erase(redeemed_.begin());
      redeemed_.push_back(key);
      msg = b; ok = true;
    }
  }
  if (ok) { codeFails_ = 0; log.emit(EventKind::Milestone, msg); return true; }
  if (msg.empty()) msg = "Code not recognized.";
  if (++codeFails_ >= 5) { codeFails_ = 0; codeLockUntilS_ = nowS + 300; }
  return false;
}

void Engine::resetCivilization(const std::string& name) {
  civ = Civilization::create(rng);
  std::string n = cleanName(name);
  if (!n.empty()) civ.name = n;
  dip.reset();
  sealedEra = SealedEra{}; attest.clearSecret(); member = false; form = 0; lastFearS_ = 0; mergedFrom_ = 0; mergeUntilS_ = 0;   // used codes stay used
  stats = Stats{};                                // new civilization, new numbers (the block list stays)
  chat.clearMessages();
  log.events.clear();
  log.tick = 0;
  log.emitf(EventKind::Info, "A new people awaken in the Stone Age: %s", civ.name.c_str());
  chronicle.clear(); dip.dreadUntilS = 0; lastEra_ = -1; prev_ = Prev{};
  wonderProg_[0] = wonderProg_[1] = wonderProg_[2] = 0.f;
  wonders = 0; milestones = 0; fx = SkyFx{}; goldenLeft = 0; dip.feuds.clear();
  chronicleAdd("A new people awoke in the Stone Age");
  lastNowS_ = 0;
}

bool Engine::rename(const std::string& name) {
  std::string n = cleanName(name);
  if (n.empty()) return false;
  civ.name = n;
  log.emitf(EventKind::Info, "Your people are now known as %s.", n.c_str());
  return true;
}

void Engine::tick() {
  const WonderTotals wt = wonderTotals(wonders);   // wonders and a Golden Age shape this turn's output
  civ.boostSci = wt.science; civ.boostOut = wt.output * (goldenLeft ? 1.25f : 1.f); civ.boostCap = wt.capacity; civ.boostDef = wt.defense;
  if (goldenLeft) goldenLeft--;
  if (sealedEra.active || member) {               // special mode: fixed rules
    civ.tick++; log.tick = civ.tick; civ.starving = false;
    wonders = (1u << ERA_COUNT) - 1u;
    if (rng.chance(1.f / 240.f)) randomEvent();
    stats.peakPop = std::max(stats.peakPop, static_cast<uint32_t>(civ.pop()));
    civ.popf = std::min(civ.popf * 1.0002f + 5.f, 4.0e7f);
    for (int r = 0; r < RES_COUNT; r++) civ.res[r] = std::max(civ.res[r], 1.0e6f);
    watchMilestones();
    return;
  }
  civ.step(rng, log, dip.allyCount(), dip.threatened(lastNowS_));
  stats.peakPop = std::max(stats.peakPop, static_cast<uint32_t>(civ.pop()));
  maybeBuildWonder();
  if (rng.chance(1.f / 240.f)) randomEvent();
  watchMilestones();
}

// A wonder is a project: once its era is reached, every turn the people set aside a tenth of their stored stone, wood and
// metal until they have gathered five times their population of each. At normal pace that takes a short while.
void Engine::maybeBuildWonder() {
  int e = 0; while (e < ERA_COUNT && (wonders & (1u << e))) e++;
  if (e >= ERA_COUNT || e > civ.eraIdx()) return;
  const float cost = 5.f * civ.popf;
  const int n = e >= 1 ? 3 : 2;                                      // stone and wood; metal too from the Bronze Age
  static const int res[3] = {STONE, WOOD, METAL};
  bool done = true;
  for (int k = 0; k < n; k++) {
    float need = cost - wonderProg_[k];
    if (need > 0) { float take = std::min(need, civ.res[res[k]] * 0.10f); civ.res[res[k]] -= take; wonderProg_[k] += take; }
    if (wonderProg_[k] < cost) done = false;
  }
  if (!done) return;
  wonders |= 1u << e;
  wonderProg_[0] = wonderProg_[1] = wonderProg_[2] = 0.f;
  const WonderDef& w = wonderDef(e);
  std::string wtext = std::string("Wonder complete: ") + w.name + "! +" + std::to_string(w.percent) + "% " + wonderBonusName(w.kind);
  log.emit(EventKind::Milestone, wtext);
  chronicleAdd(std::string("Raised the ") + w.name);
}

// Rare events: some bring fortune or loss, the sky ones also put a show on the Civ screen for a few minutes.
void Engine::randomEvent() {
  if (fx.id && lastNowS_ < fx.untilS) return;
  const int roll = rng.irange(0, 9);
  const bool visualOnly = sealedEra.active || member;
  if (visualOnly && roll > 5) return;
  const float cap = civ.storageCap(); const int e = civ.eraIdx();
  auto show = [&](uint8_t id) { if (lastNowS_) { fx.id = id; fx.untilS = lastNowS_ + 300; } };
  if (roll <= 1) {
    show(1);
    if (visualOnly) log.emit(EventKind::Info, "A meteor shower lights the sky");
    else { civ.res[STONE] += 0.15f * cap; if (e >= 1) civ.res[METAL] += 0.12f * cap; log.emit(EventKind::Milestone, "A meteor shower! Stone and metal fall from the sky"); }
  } else if (roll == 2) {
    show(2);
    if (visualOnly) log.emit(EventKind::Info, "The sun goes dark in a total eclipse");
    else { int k = 80 * (1 + e); civ.res[KNOW] += static_cast<float>(k); log.emitf(EventKind::Milestone, "A total eclipse! Scholars gain %d knowledge", k); }
  } else if (roll <= 4) {
    show(3);
    if (visualOnly) log.emit(EventKind::Info, "Lights dance across the sky");
    else { civ.popf = std::max(civ.popf, std::min(civ.popf * 1.02f, civ.popCap())); log.emit(EventKind::Info, "The aurora lifts your people's spirits"); }
  } else if (roll == 5) {
    show(4);
    if (visualOnly) log.emit(EventKind::Info, "A bright comet crosses the sky");
    else { int k = 150 * (1 + e); civ.res[KNOW] += static_cast<float>(k); log.emitf(EventKind::Milestone, "A bright comet! Scholars gain %d knowledge", k); }
  } else if (roll == 6) {
    civ.res[WOOD] *= 0.88f; civ.res[STONE] *= 0.88f; civ.popf = std::max(B::MIN_POP, civ.popf * 0.98f);
    log.emit(EventKind::Danger, "An earthquake! Stores are damaged and some are lost");
  } else if (roll == 7) {
    goldenLeft = 180; log.emit(EventKind::Milestone, "A Golden Age begins! Output rises for a while"); chronicleAdd("A Golden Age began");
  } else {
    for (int r = FOOD; r <= METAL; r++) civ.res[r] += 0.12f * cap;
    log.emit(EventKind::Discovery, "Wandering merchants trade freely with your people");
  }
}

// ---- meeting milestones: one reward each, the first time a counter reaches its mark
namespace {
struct MileDef { const char* text; int stat; uint32_t need; };
// stat: 0 civs met, 1 trades, 2 alliances, 3 raids repelled, 4 raids won, 5 meetings, 6 peoples converted
const MileDef kMiles[Engine::kMilestoneCount] = {
    {"Met 3 peoples", 0, 3},        {"Met 5 peoples", 0, 5},       {"Met 10 peoples", 0, 10},    {"Met 25 peoples", 0, 25},
    {"Met 50 peoples", 0, 50},      {"10 trades done", 1, 10},     {"50 trades done", 1, 50},    {"200 trades done", 1, 200},
    {"3 alliances made", 2, 3},     {"10 alliances made", 2, 10},  {"5 raids repelled", 3, 5},   {"25 raids repelled", 3, 25},
    {"5 raids won", 4, 5},          {"25 meetings", 5, 25},        {"100 meetings", 5, 100},     {"3 peoples converted", 6, 3}};
}
const char* Engine::milestoneName(int i) { return i >= 0 && i < kMilestoneCount ? kMiles[i].text : ""; }

void Engine::claimMilestones(bool silent) {
  const uint32_t have[7] = {stats.civsMet, stats.trades, stats.alliances, stats.defended, stats.raidsWon, stats.meetings, stats.converted};
  for (int i = 0; i < kMilestoneCount; i++) {
    if ((milestones & (1u << i)) || have[kMiles[i].stat] < kMiles[i].need) continue;
    milestones |= 1u << i;
    if (silent) continue;
    int k = (200 + 60 * i) * (1 + civ.eraIdx());
    if (!member && !sealedEra.active) { civ.res[KNOW] += static_cast<float>(k); log.emitf(EventKind::Milestone, "Milestone: %s! +%d knowledge", kMiles[i].text, k); }
    else log.emitf(EventKind::Milestone, "Milestone: %s!", kMiles[i].text);
    chronicleAdd(std::string("Milestone: ") + kMiles[i].text);
  }
}

void Engine::poll(uint32_t nowS) {
  lastNowS_ = nowS;
  dip.poll(nowS);
}

void Engine::onPacket(const uint8_t* d, size_t n, uint32_t nowS) {
  lastNowS_ = nowS;
  dip.onPacket(d, n, nowS);
}

std::vector<std::vector<uint8_t>> Engine::takeOutbox() {
  std::vector<std::vector<uint8_t>> out;
  out.swap(dip.outbox);
  return out;
}

uint32_t Engine::catchUp(uint32_t elapsedS, uint32_t secondsPerTick, uint32_t maxTicks) {
  uint32_t n = secondsPerTick ? elapsedS / secondsPerTick : 0;
  if (n > maxTicks) n = maxTicks;
  log.muteAlerts = true;
  for (uint32_t i = 0; i < n; i++) tick();
  log.muteAlerts = false;
  if (n) log.emitf(EventKind::Info, "While you were away: %u turns passed", n);
  return n;
}

// ---- persistence ----
std::vector<uint8_t> Engine::serialize() const {
  Civilization snap = civ;           // fold pending-trade escrow back in so nothing is lost on restart
  dip.escrow(snap.res);
  ByteWriter w;
  w.u8('C'); w.u8('Z'); w.u8('S'); w.u8('V'); w.u8(kSaveVersion);
  for (uint32_t v : rng.s) w.u32(v);
  snap.write(w);
  dip.write(w);
  w.u32(upd.version);
  w.u8('X');                                    // extension block (absent in older saves)
  w.u8(static_cast<uint8_t>(redeemed_.size())); for (uint64_t u : redeemed_) w.u64(u);
  w.u8(attest.signer ? attest.role : 0); if (attest.signer) for (int i = 0; i < 32; i++) w.u8(attest.seed[i]);
  w.u8(static_cast<uint8_t>(attest.seen.size())); for (auto& s : attest.seen) { w.u32(s.id); w.u32(s.lastS); }
  w.u8(form);                                   // 0 none, 1 Singularity, 2 Warmind, 3 Omega (old saves: 1 = member)
  w.u8('T'); stats.write(w); chat.write(w);       // statistics + chat block list (absent in older saves)
  w.u8('H'); w.u32(dip.dreadUntilS);              // history: Dread timer + the Chronicle (absent in older saves)
  w.u8(static_cast<uint8_t>(chronicle.size()));
  for (const ChronEntry& c : chronicle) { w.u32(static_cast<uint32_t>(c.year)); w.u8(static_cast<uint8_t>(c.text.size())); for (char ch : c.text) w.u8(static_cast<uint8_t>(ch)); }
  w.u8('W'); w.u32(wonders); w.u32(milestones); w.u16(goldenLeft); w.u8(fx.id); w.u32(fx.untilS);     // wonders, milestones, sky event, feuds (absent in older saves)
  w.u8(static_cast<uint8_t>(dip.feuds.size())); for (const auto& f : dip.feuds) { w.u32(f.id); w.u8(f.raids); }
  w.u8('P'); for (int k = 0; k < 3; k++) w.f32(wonderProg_[k]);   // wonder in progress (absent in 2.0.0 saves)
  w.u32(crc32(w.buf.data(), w.buf.size()));
  return w.buf;
}

bool Engine::deserialize(const std::vector<uint8_t>& data) {
  if (data.size() < 9) return false;
  size_t body = data.size() - 4;
  uint32_t want = data[body] | (data[body + 1] << 8) | (data[body + 2] << 16) | (static_cast<uint32_t>(data[body + 3]) << 24);
  if (crc32(data.data(), body) != want) return false;
  ByteReader r(data.data(), body);
  if (r.u8() != 'C' || r.u8() != 'Z' || r.u8() != 'S' || r.u8() != 'V' || r.u8() != kSaveVersion) return false;
  Rng newRng; Civilization newCiv; Diplomacy tmp(newCiv, newRng, log);
  for (uint32_t& v : newRng.s) v = r.u32();
  if (!newCiv.read(r) || !tmp.read(r)) return false;
  uint32_t packVersion = r.u32();
  if (!r.ok()) return false;
  std::vector<uint64_t> newRedeemed; std::vector<Attestation::Seen> newSeen; bool hasSeed = false; uint8_t wasForm = 0; uint8_t seed[32] = {0};
  Stats newStats; Chat newChat; uint32_t newDread = 0; std::deque<ChronEntry> newChron;
  uint32_t newWonders = 0, newMiles = 0; uint16_t newGolden = 0; SkyFx newFx; std::vector<Diplomacy::Feud> newFeuds; bool hasW = false; float newProg[3] = {0, 0, 0};
  if (r.remaining() > 0) {
    if (r.u8() != 'X') return false;
    for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) newRedeemed.push_back(r.u64());
    hasSeed = r.u8() != 0; if (hasSeed) for (int i = 0; i < 32; i++) seed[i] = r.u8();
    for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) { Attestation::Seen s; s.id = r.u32(); s.lastS = r.u32(); newSeen.push_back(s); }
    wasForm = r.remaining() ? r.u8() : 0; if (wasForm > 3) wasForm = 0;
    if (!r.ok()) return false;
    if (r.remaining() > 0) {
      if (r.u8() != 'T') return false;
      newStats.read(r); newChat.read(r);
      if (r.remaining() > 0) {
        if (r.u8() != 'H') return false;
        newDread = r.u32();
        for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) {
          ChronEntry c; c.year = static_cast<int32_t>(r.u32());
          for (size_t k = 0, m = r.u8(); k < m && r.ok(); k++) c.text += static_cast<char>(r.u8());
          newChron.push_back(c);
        }
        if (!r.ok()) return false;
        if (r.remaining() > 0) {
          if (r.u8() != 'W') return false;
          newWonders = r.u32(); newMiles = r.u32(); newGolden = r.u16(); newFx.id = r.u8(); newFx.untilS = r.u32(); hasW = true;
          for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) { Diplomacy::Feud f; f.id = r.u32(); f.raids = r.u8(); newFeuds.push_back(f); }
          if (!r.ok()) return false;
          if (r.remaining() > 0) {
            if (r.u8() != 'P') return false;
            for (int k = 0; k < 3; k++) newProg[k] = r.f32();
            if (!r.ok()) return false;
          }
        }
      }
    }
  }
  rng = newRng; civ = newCiv;
  dip.peers = tmp.peers;
  dip.shieldUntilS = tmp.shieldUntilS; dip.lastRaidSentS = tmp.lastRaidSentS;
  dip.lastRaidedS = tmp.lastRaidedS; dip.nextId = tmp.nextId; dip.nextBeaconS = 0;
  dip.outbox.clear();
  upd.version = packVersion;
  redeemed_ = newRedeemed; attest.seen = newSeen; form = wasForm; member = wasForm != 0; lastFearS_ = 0; mergedFrom_ = 0;
  stats = newStats; chat.blocked = newChat.blocked; chat.clearMessages();
  chronicle = newChron; dip.dreadUntilS = newDread;
  for (int k = 0; k < 3; k++) wonderProg_[k] = std::isfinite(newProg[k]) && newProg[k] > 0 ? newProg[k] : 0.f;
  wonders = newWonders; milestones = newMiles; goldenLeft = newGolden; fx = newFx; dip.feuds = newFeuds;
  if (form) wonders = (1u << ERA_COUNT) - 1u;
  lastEra_ = civ.eraIdx(); prev_ = {stats.alliances, stats.raidsWon, stats.defended, stats.plundered, stats.civsMet};
  if (!hasW) claimMilestones(true);          // an older save: do not hand out every past reward at once
  sealedEra = SealedEra{}; attest.clearSecret();
  if (hasSeed) activateSecret(seed, false);       // restore
  std::memset(seed, 0, sizeof seed);
  return true;
}

namespace {
bool atomicWrite(const std::string& path, const std::vector<uint8_t>& d) {
  std::string tmp = path + ".tmp";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size() && std::fflush(f) == 0 && fsync(fileno(f)) == 0;
  ok = (std::fclose(f) == 0) && ok;
  if (!ok) { std::remove(tmp.c_str()); return false; }
  return std::rename(tmp.c_str(), path.c_str()) == 0;
}
bool readFile(const std::string& path, std::vector<uint8_t>& d, size_t maxBytes) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  d.clear();
  uint8_t buf[512];
  size_t n;
  bool ok = true;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
    if (d.size() + n > maxBytes) { ok = false; break; }
    d.insert(d.end(), buf, buf + n);
  }
  std::fclose(f);
  return ok;
}
}  // namespace

bool Engine::saveFile(const std::string& path) const { return atomicWrite(path, serialize()); }

bool Engine::loadFile(const std::string& path) {
  std::vector<uint8_t> d;
  return readFile(path, d, 1u << 20) && deserialize(d);
}

UpdateResult Engine::applyUpdatePack(const std::vector<uint8_t>& pack, bool reapply) {
  UpdateInfo info;
  UpdateResult r = upd.apply(pack.data(), pack.size(), reapply, &info);
  if (r == UpdateResult::Ok) {
    lastUpdate = info;
    if (!reapply) log.emitf(EventKind::Info, "Update %u installed: %s", info.version, info.message.c_str());
  } else if (r != UpdateResult::Disabled || !reapply) {
    log.emitf(EventKind::Info, "Update rejected: %s", updateResultText(r));
  }
  return r;
}

UpdateResult Engine::installUpdateFile(const std::string& packPath, const std::string& storePath) {
  std::vector<uint8_t> d;
  if (!readFile(packPath, d, kPackMaxSize)) return UpdateResult::Malformed;
  UpdateResult r = applyUpdatePack(d, false);
  if (r == UpdateResult::Ok && !atomicWrite(storePath, d))
    log.emitf(EventKind::Info, "Update applied but could not be saved; it will be lost on restart");
  return r;
}

UpdateResult Engine::loadStoredUpdate(const std::string& storePath) {
  std::vector<uint8_t> d;
  if (!readFile(storePath, d, kPackMaxSize) || d.empty()) return UpdateResult::Ok;  // nothing stored
  return applyUpdatePack(d, true);
}

void Engine::sendChat(const std::string& msg) {
  // Record chat message in history
  chat.broadcast(msg);
  log.emitf(EventKind::Info, "Chat: %s", msg.c_str());
}

}  // namespace cz
