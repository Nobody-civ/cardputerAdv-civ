// Chooses which radios are active, fails over when one disappears, paces transmissions
// (duty cycle), drops stale frames and removes duplicates heard on more than one radio.
//
// Default mode LoraPlusBle: Bluetooth is always on (so a phone-less, hardware-less unit and a
// LoRa-equipped unit can still meet), and LoRa is ADDED when the unit is detected. If you want the
// strict "Bluetooth only when LoRa is not connected" behaviour, use RadioMode::LoraPreferred.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../core/engine.h"
#include "radio.h"

namespace cz {

enum class RadioMode : uint8_t {
  LoraPlusBle,    // BLE always; LoRa added when detected   (default)
  LoraPreferred,  // LoRa when detected; BLE only while LoRa is not available
  BleOnly,
  LoraOnly
};

struct RadioPolicy {
  RadioMode mode = RadioMode::LoraPlusBle;
  uint32_t probeEveryMs = 5000;
  uint32_t loraStableProbes = 2;     // consecutive "present" probes before LoRa is switched on (anti-flapping)
  uint32_t retryMinMs = 5000, retryMaxMs = 60000;
  uint32_t frameTtlMs = 20000;       // a queued frame older than this is dropped, not sent late
  size_t maxQueue = 16;
  float loraDuty = 1.0f;             // fraction of time allowed on air; EU868 needs <= 0.01, US915 has no duty limit
  float bleDuty = 1.0f;
  uint32_t dedupeMs = 3000;
};

class RadioManager {
 public:
  explicit RadioManager(RadioPolicy p = RadioPolicy()) : policy_(p) {}
  void add(IRadio* r);                              // register a radio (any order)
  void setPolicy(const RadioPolicy& p) { policy_ = p; }
  const RadioPolicy& policy() const { return policy_; }

  void service(uint32_t nowMs);                     // call every ~100 ms
  void send(const std::vector<uint8_t>& frame, uint32_t nowMs);
  std::vector<std::vector<uint8_t>> takeReceived();

  bool active(RadioKind k) const;
  std::string status() const;                       // "LoRa + Bluetooth" | "LoRa" | "Bluetooth" | "No radio"
  std::function<void(const std::string&)> onStatusChange;
  uint32_t dropped() const { return dropped_; }     // frames that expired or were refused

 private:
  struct Slot {
    IRadio* r;
    bool wasWanted = false;
    uint32_t nextProbeMs = 0, failedUntilMs = 0, retryMs = 0, okProbes = 0;
    float tokens = 0; uint32_t lastTokenMs = 0; bool tokensInit = false;
  };
  struct Out { std::vector<uint8_t> frame; uint32_t enqMs; uint32_t sentMask; };
  struct Seen { uint32_t hash, ms; };

  bool wanted(const Slot& s) const;
  float duty(const Slot& s) const;
  void notifyIfChanged();

  RadioPolicy policy_;
  std::vector<Slot> slots_;
  std::vector<Out> txq_;
  std::vector<Seen> seen_;
  std::vector<std::vector<uint8_t>> rx_;
  std::string lastStatus_;
  uint32_t dropped_ = 0;
};

// One call per loop iteration wires an Engine to a RadioManager.
inline void pumpRadios(Engine& e, RadioManager& m, uint32_t nowMs, uint32_t nowS) {
  m.service(nowMs);
  for (auto& f : m.takeReceived()) e.onPacket(f.data(), f.size(), nowS);
  e.poll(nowS);
  for (auto& f : e.takeOutbox()) m.send(f, nowMs);
}

}  // namespace cz
