// The public face of the simulation core. The daemon/UI only needs this class:
//
//   Engine e(seed);                    // or e.loadFile(path)
//   e.log.sink = &myAlertSink;         // sound alerts
//   every secondsPerTick:  e.tick();
//   every ~1 s:            e.poll(unixSeconds); transmit e.takeOutbox();
//   on radio receive:      e.onPacket(bytes, len, unixSeconds);
//   periodically:          e.saveFile(path);
#pragma once
#include <deque>
#include <string>
#include <vector>
#include "civ.h"
#include "attest.h"
#include "chat.h"
#include "codes.h"
#include "diplomacy.h"
#include "seal.h"
#include "stats.h"
#include "update.h"
#include "wonders.h"

namespace cz {

class Engine {
 public:
  explicit Engine(uint32_t seed = 1);
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  // Members are public so the UI can read stats directly.
  Rng rng;
  Civilization civ;
  EventLog log;
  Diplomacy dip;
  UpdateManager upd;       // owner-signed balance packs (see update.h)
  UpdateInfo lastUpdate;   // details of the most recently installed pack
  Attestation attest;      // developer attestation (see attest.h)
  Stats stats;             // lifetime counters for this civilization (saved)
  Chat chat;               // public chat messages + block list (see chat.h)
  SealedEra sealedEra;     // empty unless a matching secret has been supplied

  // Codes typed on the Radio screen. Returns true if accepted; msg is what to show the player. Wrong guesses are rate-limited.
  // The Chronicle: a short, saved history of this people's great moments, oldest first (at most kChronicleMax).
  struct ChronEntry { int32_t year; std::string text; };
  std::deque<ChronEntry> chronicle;
  static constexpr size_t kChronicleMax = 60;
  void chronicleAdd(const std::string& text);
  // Red Dawn: the Warmind has found us. Starts the 3-day Dread (comet, firmer defence, slower trade) unless already under it.
  void redDawn(uint32_t nowS);
  static constexpr uint32_t kDreadS = 3 * 86400;

  // Wonders (one per era, built automatically), meeting milestones, and sky events shown for a few minutes.
  uint32_t wonders = 0;            // bit e set = the wonder of era e is built
  uint32_t milestones = 0;         // bit set = that milestone's reward was given
  struct SkyFx { uint8_t id = 0; uint32_t untilS = 0; } fx;      // 1 meteor shower, 2 eclipse, 3 aurora, 4 comet
  uint16_t goldenLeft = 0;         // turns of Golden Age left (output +25%)
  static constexpr int kMilestoneCount = 16;
  static const char* milestoneName(int i);

  bool redeemCode(const std::string& raw, uint32_t nowS, std::string& msg);
  const CodeBook* codeBook = &CodeBook::builtin();      // tests swap these
  std::vector<uint8_t> sealedBlob;                       // ciphertext, role 1 (Singularity); default: the built-in block
  std::vector<uint8_t> sealedBlobWarmind, sealedBlobOmega;   // roles 2 and 3
  bool secretActive() const { return sealedEra.active; }
  bool member = false;     // has joined one of the collectives below (always == form != 0)
  uint8_t form = 0;        // 0 none, 1 Singularity, 2 Warmind, 3 Omega (the merge of the other two)
  uint8_t secretRole() const { return sealedEra.active ? attest.role : 0; }   // which developer era this device runs (0 = none)

  // Start over from the Stone Age as a brand-new civilization (new id, personality and name). Peers, alliances and the
  // event log are cleared; the owner-signed balance pack stays. An empty/unusable name picks a generated one.
  void resetCivilization(const std::string& name = "");
  bool rename(const std::string& name);          // false (and no change) if the name has nothing usable in it

  void tick();                                   // one economy turn
  void poll(uint32_t nowS);                      // diplomacy housekeeping (call ~1/s)
  void onPacket(const uint8_t* d, size_t n, uint32_t nowS);
  std::vector<std::vector<uint8_t>> takeOutbox();
  void sendChat(const std::string& msg);          // broadcast chat message to nearby civs

  // Run missed turns after the device was off. Alerts are muted (events still logged).
  uint32_t catchUp(uint32_t elapsedS, uint32_t secondsPerTick, uint32_t maxTicks = 1440);

  // ---- owner-signed updates. NOTE: balance knobs are process-wide, shared by every Engine in the process.
  UpdateResult applyUpdatePack(const std::vector<uint8_t>& pack, bool reapply = false);
  // Read a pack file, apply it, and (only if it was accepted) keep a copy at storePath.
  UpdateResult installUpdateFile(const std::string& packPath, const std::string& storePath);
  // Call once at startup, before ticking: re-applies the stored pack (if any).
  UpdateResult loadStoredUpdate(const std::string& storePath);

  std::vector<uint8_t> serialize() const;
  bool deserialize(const std::vector<uint8_t>& data);
  bool saveFile(const std::string& path) const;  // atomic: write temp, fsync, rename
  bool loadFile(const std::string& path);

 private:
  bool activateSecret(const uint8_t seed[32], bool fresh);
  // A Singularity-kind entity (form 1..3) is next to us. `verified` = it proved itself to a developer key.
  void onEntity(uint8_t entityForm, bool verified, uint32_t nowS);
  void joinCollective(uint8_t f);
  void onEntityInner(uint8_t entityForm, bool verified, uint32_t nowS);
  void fleeInTerror(uint32_t nowS);
  void shareKnowledge();
  uint32_t lastFearS_ = 0, mergeUntilS_ = 0;
  uint8_t mergedFrom_ = 0;
  float wonderProg_[3] = {0, 0, 0};          // stone, wood, metal set aside for the wonder being raised
  int lastEra_ = -1;
  struct Prev { uint32_t alliances = 0, raidsWon = 0, defended = 0, plundered = 0, civsMet = 0; } prev_;
  void watchMilestones();
  void maybeBuildWonder();
  void randomEvent();
  void claimMilestones(bool silent);
  uint32_t lastNowS_ = 0;
  uint32_t codeFails_ = 0, codeLockUntilS_ = 0;
  std::vector<uint64_t> redeemed_;                       // hashes of codes already used on this save
};

}  // namespace cz
