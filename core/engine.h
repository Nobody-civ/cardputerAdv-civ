// The public face of the simulation core. The daemon/UI only needs this class:
//
//   Engine e(seed);                    // or e.loadFile(path)
//   e.log.sink = &myAlertSink;         // sound alerts
//   every secondsPerTick:  e.tick();
//   every ~1 s:            e.poll(unixSeconds); transmit e.takeOutbox();
//   on radio receive:      e.onPacket(bytes, len, unixSeconds);
//   periodically:          e.saveFile(path);
#pragma once
#include <string>
#include <vector>
#include "civ.h"
#include "attest.h"
#include "codes.h"
#include "diplomacy.h"
#include "seal.h"
#include "update.h"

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
  SealedEra sealedEra;     // empty unless a matching secret has been supplied

  // Codes typed on the Radio screen. Returns true if accepted; msg is what to show the player. Wrong guesses are rate-limited.
  bool redeemCode(const std::string& raw, uint32_t nowS, std::string& msg);
  const CodeBook* codeBook = &CodeBook::builtin();      // tests swap these
  std::vector<uint8_t> sealedBlob;                       // ciphertext (default: the built-in block)
  bool secretActive() const { return sealedEra.active; }
  bool member = false;     // a Pre-Singularity people that met the developer's device and joined the collective

  // Start over from the Stone Age as a brand-new civilization (new id, personality and name). Peers, alliances and the
  // event log are cleared; the owner-signed balance pack stays. An empty/unusable name picks a generated one.
  void resetCivilization(const std::string& name = "");
  bool rename(const std::string& name);          // false (and no change) if the name has nothing usable in it

  void tick();                                   // one economy turn
  void poll(uint32_t nowS);                      // diplomacy housekeeping (call ~1/s)
  void onPacket(const uint8_t* d, size_t n, uint32_t nowS);
  std::vector<std::vector<uint8_t>> takeOutbox();
  
  // Send a chat message to all nearby civilizations
  void sendChat(const std::string& msg);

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
  void applyGift();
  uint32_t lastNowS_ = 0;
  uint32_t codeFails_ = 0, codeLockUntilS_ = 0;
  std::vector<uint64_t> redeemed_;                       // hashes of codes already used on this save
};

}  // namespace cz
