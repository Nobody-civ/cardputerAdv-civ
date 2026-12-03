// Everything that happens between two civilizations: discovery, trade,
// alliances, tech sharing, raids. Driven by poll(nowS) + onPacket(); outgoing
// frames are queued in `outbox` for the radio driver to transmit.
#pragma once
#include <string>
#include <vector>
#include "civ.h"
#include "attest.h"
#include "protocol.h"

namespace cz {

struct DipTunables {  // seconds; tests shrink these
  uint32_t beaconIntervalS = 30;
  uint32_t presenceS = 120;         // heard within this long => "in range"
  uint32_t encounterGapS = 600;     // silence this long, then heard again => a new meeting
  uint32_t tradeEveryS = 15;
  uint32_t tradeTimeoutS = 30;
  uint32_t proposeEveryS = 60;
  uint32_t shareEveryS = 30;
  uint32_t raidTimeoutS = 60;
  uint32_t raidCooldownS = 1800;    // attacker: min gap between its own raids
  uint32_t raidShieldS = 6 * 3600;  // defender: immune after being raided
  uint32_t raidPeerCooldownS = 12 * 3600;
  uint32_t allyLapseS = 14 * 86400; // alliance lapses if never seen for this long
  uint32_t threatS = 2 * 86400;     // "recently raided" window
};

struct Peer {
  uint32_t id = 0;
  std::string name;
  uint8_t era = 0;
  uint32_t pop = 0, atk = 0, def = 0;
  uint64_t techMask = 0;
  uint32_t firstMetS = 0, lastHeardS = 0, lastEncounterS = 0, lastTradeS = 0;
  uint32_t lastRaidFromS = 0;
  uint16_t encounters = 0;
  int16_t relation = 0;     // -100..100
  bool allied = false;
  // transient (not saved)
  uint16_t pendTradeId = 0; uint32_t pendTradeS = 0;
  uint8_t pendGive = 0, pendWant = 0; uint16_t pendGiveAmt = 0, pendWantAmt = 0;
  uint16_t pendRaidId = 0; uint32_t pendRaidS = 0;
  uint16_t lastOfferId = 0; bool lastOfferAccepted = false;
  uint32_t lastProposeS = 0, lastShareS = 0; bool pendAlly = false;
};

class Diplomacy {
 public:
  Diplomacy(Civilization& civ, Rng& rng, EventLog& log) : civ_(civ), rng_(rng), log_(log) {}

  DipTunables t;
  std::vector<Peer> peers;
  std::vector<std::vector<uint8_t>> outbox;
  uint32_t shieldUntilS = 0, lastRaidSentS = 0, lastRaidedS = 0, nextBeaconS = 0;
  uint16_t nextId = 1;
  uint32_t dreadUntilS = 0;
  struct Feud { uint32_t id; uint8_t raids; };
  std::vector<Feud> feuds;

  Attestation* att = nullptr;         // developer-attestation handler (set by Engine)
  void sendRaw(uint8_t type, uint32_t dst, const std::vector<uint8_t>& payload) { send(type, dst, payload); }
  void reset();                       // forget every peer and pending exchange (new civilization)
  void poll(uint32_t nowS);
  void onPacket(const uint8_t* d, size_t n, uint32_t nowS);

  int allyCount() const;
  bool inRange(const Peer& p, uint32_t nowS) const;
  bool threatened(uint32_t nowS) const;
  const Peer* find(uint32_t id) const;
  void escrow(float out[RES_COUNT]) const;  // resources currently held in pending trades

  void write(ByteWriter& w) const;
  bool read(ByteReader& r);

 private:
  Civilization& civ_;
  Rng& rng_;
  EventLog& log_;

  Peer* findMut(uint32_t id);
  void send(uint8_t type, uint32_t dst, const std::vector<uint8_t>& payload);
  void sendBeacon();
  void onBeacon(const Frame& f, uint32_t nowS);
  void onTradeOffer(const Frame& f, uint32_t nowS);
  void onTradeAnswer(const Frame& f, uint32_t nowS, bool accepted);
  void onRaid(const Frame& f, uint32_t nowS);
  void onRaidResult(const Frame& f, uint32_t nowS);
  void planTrade(Peer& p, uint32_t nowS);
  void planRaid(Peer& p, uint32_t nowS);
  void shareTech(Peer& p, uint32_t nowS);
  void makeAlly(Peer& p);
};

}  // namespace cz
