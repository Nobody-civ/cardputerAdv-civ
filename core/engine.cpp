#include "engine.h"
#include <cstdio>
#include <unistd.h>
#include <cstring>
#include "attest_key.h"
#include "ed25519.h"
#include "sealed_blob.h"
#include "update.h"

namespace cz {

namespace {
constexpr uint8_t kSaveVersion = 2;  // v2: 64-bit tech mask
}

Engine::Engine(uint32_t seed) : rng(seed), civ(Civilization::create(rng)), dip(civ, rng, log), attest(rng, log) {
  std::memcpy(attest.pub, kAttestPub, 32);
  if (kSealedBlobLen > 0) sealedBlob.assign(kSealedBlob, kSealedBlob + kSealedBlobLen);
  dip.att = &attest;
  attest.send = [this](uint8_t type, uint32_t dst, const std::vector<uint8_t>& pl) { dip.sendRaw(type, dst, pl); };
  attest.selfId = [this]() { return civ.id; };
  attest.onGift = [this](uint32_t, uint32_t) { applyGift(); };
  attest.canReceive = [this]() { return !member && !sealedEra.active; };
}

// A proven visitor shares knowledge: a large one-off research bonus.
void Engine::applyGift() {
  if (civ.eraIdx() >= ERA_COUNT - 1) {            // already at the Pre-Singularity phase: nothing left to learn, they join
    member = true;
    civ.techMask = (1ull << TECH_COUNT) - 1ull; civ.targetTech = -1; civ.atThreshold = true; civ.starving = false;
    civ.popf = std::max(civ.popf, 1.0e6f);
    log.emitf(EventKind::Milestone, "%s has become part of the Singularity!", civ.name.c_str());
    return;
  }
  civ.giftTechs(rng, log, 4);
  civ.res[KNOW] += 800.f + civ.res[KNOW] * 0.5f;
  log.emitf(EventKind::Milestone, "A mysterious visitor shared great knowledge with your people!");
}

bool Engine::activateSecret(const uint8_t seed[32], bool fresh) {
  if (!attest.enabled() || sealedBlob.empty()) return false;
  uint8_t pk[32]; ed25519_pubkey(seed, pk);
  uint8_t diff = 0; for (int i = 0; i < 32; i++) diff |= pk[i] ^ attest.pub[i];
  if (diff) return false;
  std::vector<uint8_t> plain; SealedEra e;
  if (!unsealBlob(sealedBlob.data(), sealedBlob.size(), seed, plain) || !parseSealedEra(plain, e)) return false;
  sealedEra = e;
  attest.signer = true; std::memcpy(attest.seed, seed, 32);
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
  sealedEra = SealedEra{}; attest.clearSecret(); member = false;   // used codes stay used
  log.events.clear();
  log.tick = 0;
  log.emitf(EventKind::Info, "A new people awaken in the Stone Age: %s", civ.name.c_str());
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
  if (sealedEra.active || member) {               // special mode: fixed rules
    civ.tick++; log.tick = civ.tick; civ.starving = false;
    civ.popf = std::min(civ.popf * 1.0002f + 5.f, 4.0e7f);
    for (int r = 0; r < RES_COUNT; r++) civ.res[r] = std::max(civ.res[r], 1.0e6f);
    return;
  }
  civ.step(rng, log, dip.allyCount(), dip.threatened(lastNowS_));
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

void Engine::sendChat(const std::string& msg) {
  // Build chat packet: [sender name (12 bytes)][message text]
  ByteWriter w;
  std::string sender = cleanName(civ.name);
  if (sender.empty()) sender = "Unknown";
  w.fixedStr(sender, 12);
  for (char c : msg) {
    if (c >= 32 && c < 127) w.u8(c);  // printable ASCII only
  }
  dip.sendRaw(PKT_CHAT, 0, w.buf);  // broadcast to all nearby civs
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
  w.u8(attest.signer ? 1 : 0); if (attest.signer) for (int i = 0; i < 32; i++) w.u8(attest.seed[i]);
  w.u8(static_cast<uint8_t>(attest.seen.size())); for (auto& s : attest.seen) { w.u32(s.id); w.u32(s.lastS); }
  w.u8(member ? 1 : 0);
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
  std::vector<uint64_t> newRedeemed; std::vector<Attestation::Seen> newSeen; bool hasSeed = false, wasMember = false; uint8_t seed[32] = {0};
  if (r.remaining() > 0) {
    if (r.u8() != 'X') return false;
    for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) newRedeemed.push_back(r.u64());
    hasSeed = r.u8() == 1; if (hasSeed) for (int i = 0; i < 32; i++) seed[i] = r.u8();
    for (size_t i = 0, n = r.u8(); i < n && r.ok(); i++) { Attestation::Seen s; s.id = r.u32(); s.lastS = r.u32(); newSeen.push_back(s); }
    wasMember = r.remaining() ? r.u8() == 1 : false;
    if (!r.ok()) return false;
  }
  rng = newRng; civ = newCiv;
  dip.peers = tmp.peers;
  dip.shieldUntilS = tmp.shieldUntilS; dip.lastRaidSentS = tmp.lastRaidSentS;
  dip.lastRaidedS = tmp.lastRaidedS; dip.nextId = tmp.nextId; dip.nextBeaconS = 0;
  dip.outbox.clear();
  upd.version = packVersion;
  redeemed_ = newRedeemed; attest.seen = newSeen; member = wasMember;
  sealedEra = SealedEra{}; attest.clearSecret();
  if (hasSeed) activateSecret(seed, false);       // restore
  std::memset(seed, 0, sizeof seed);
  return true;
}

namespace {
bool atomicWrite(const std::string& path, const std::vector<uint8_t>& d) {
  Serial.printf("[SAVE] Writing %zu bytes to %s\n", d.size(), path.c_str());
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    Serial.printf("[SAVE] ERROR: fopen failed for %s\n", path.c_str());
    return false;
  }
  size_t written = std::fwrite(d.data(), 1, d.size(), f);
  if (written != d.size()) {
    Serial.printf("[SAVE] ERROR: fwrite wrote %zu of %zu bytes\n", written, d.size());
    std::fclose(f);
    return false;
  }
  if (std::fflush(f) != 0) {
    Serial.println("[SAVE] ERROR: fflush failed");
    std::fclose(f);
    return false;
  }
  if (std::fclose(f) != 0) {
    Serial.println("[SAVE] ERROR: fclose failed");
    return false;
  }
  // Verify file was written by checking size
  FILE* verify = std::fopen(path.c_str(), "rb");
  if (verify) {
    fseek(verify, 0, SEEK_END);
    long fileSize = ftell(verify);
    fclose(verify);
    Serial.printf("[SAVE] SUCCESS: File written and verified (%ld bytes)\n", fileSize);
    return true;
  }
  Serial.println("[SAVE] ERROR: Could not verify file after write");
  return false;
}
bool readFile(const std::string& path, std::vector<uint8_t>& d, size_t maxBytes) {
  Serial.printf("[LOAD] Reading from %s\n", path.c_str());
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) {
    Serial.printf("[LOAD] ERROR: fopen failed for %s (file may not exist)\n", path.c_str());
    return false;
  }
  d.clear();
  uint8_t buf[512];
  size_t n;
  bool ok = true;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
    if (d.size() + n > maxBytes) { ok = false; break; }
    d.insert(d.end(), buf, buf + n);
  }
  std::fclose(f);
  if (!ok) {
    Serial.println("[LOAD] ERROR: File too large");
    return false;
  }
  Serial.printf("[LOAD] Read %zu bytes\n", d.size());
  return true;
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

}  // namespace cz
