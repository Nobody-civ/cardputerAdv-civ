#include "radio_manager.h"
#include <algorithm>
#include "../core/bytes.h"

namespace cz {

void RadioManager::add(IRadio* r) {
  Slot s; s.r = r;
  slots_.push_back(s);
  // LoRa slots are serviced before BLE slots so LoraPreferred can react in the same tick.
  std::stable_sort(slots_.begin(), slots_.end(), [](const Slot& a, const Slot& b) { return a.r->kind() < b.r->kind(); });
}

bool RadioManager::active(RadioKind k) const {
  for (auto& s : slots_) if (s.r->kind() == k && s.r->isOpen()) return true;
  return false;
}

bool RadioManager::wanted(const Slot& s) const {
  bool lora = s.r->kind() == RadioKind::Lora;
  switch (policy_.mode) {
    case RadioMode::BleOnly:       return !lora;
    case RadioMode::LoraOnly:      return lora;
    case RadioMode::LoraPlusBle:   return true;
    case RadioMode::LoraPreferred: return lora || !active(RadioKind::Lora);
  }
  return true;
}

float RadioManager::duty(const Slot& s) const { return s.r->kind() == RadioKind::Lora ? policy_.loraDuty : policy_.bleDuty; }

std::string RadioManager::status() const {
  bool l = active(RadioKind::Lora), b = active(RadioKind::Ble);
  return l && b ? "LoRa + Bluetooth" : l ? "LoRa" : b ? "Bluetooth" : "No radio";
}

void RadioManager::notifyIfChanged() {
  std::string st = status();
  if (st != lastStatus_) { lastStatus_ = st; if (onStatusChange) onStatusChange(st); }
}

void RadioManager::service(uint32_t now) {
  // 1) open / close / fail over
  for (auto& s : slots_) {
    IRadio* r = s.r;
    bool want = wanted(s);
    if (r->isOpen()) {
      if (!r->healthy()) {
        r->close();
        s.retryMs = s.retryMs ? std::min(s.retryMs * 2, policy_.retryMaxMs) : policy_.retryMinMs;
        s.failedUntilMs = now + s.retryMs;
        s.okProbes = 0;
      } else if (!want) {
        r->close();
        s.okProbes = 0;
      }
    } else if (want) {
      if (!s.wasWanted) s.nextProbeMs = now;          // just became wanted (e.g. LoRa dropped): look right away
      bool lora = r->kind() == RadioKind::Lora;
      if (now >= s.failedUntilMs && now >= s.nextProbeMs) {
        s.nextProbeMs = now + policy_.probeEveryMs;
        if (r->probe() == Probe::Present) {
          s.okProbes++;
          uint32_t need = lora ? policy_.loraStableProbes : 1;
          if (s.okProbes >= need) {
            if (r->open()) { s.retryMs = 0; s.okProbes = 0; }
            else {
              s.retryMs = s.retryMs ? std::min(s.retryMs * 2, policy_.retryMaxMs) : policy_.retryMinMs;
              s.failedUntilMs = now + s.retryMs;
              s.okProbes = 0;
            }
          } else if (need > 1) s.nextProbeMs = now + std::max<uint32_t>(500, policy_.probeEveryMs / 5);   // confirm quickly
        } else s.okProbes = 0;
      }
    }
    s.wasWanted = want;
  }

  // 2) drive the open radios and collect what they heard (dropping cross-radio duplicates)
  seen_.erase(std::remove_if(seen_.begin(), seen_.end(), [&](const Seen& x) { return now - x.ms > policy_.dedupeMs; }), seen_.end());
  for (auto& s : slots_) {
    if (!s.r->isOpen()) continue;
    s.r->service(now);
    std::vector<std::vector<uint8_t>> got;
    s.r->receive(got);
    for (auto& f : got) {
      uint32_t h = crc32(f.data(), f.size());
      bool dup = false;
      for (auto& x : seen_) if (x.hash == h) { dup = true; break; }
      if (dup) continue;
      seen_.push_back({h, now});
      rx_.push_back(std::move(f));
    }
  }

  // 3) transmit: expire stale frames, pace by duty cycle
  uint32_t before = static_cast<uint32_t>(txq_.size());
  txq_.erase(std::remove_if(txq_.begin(), txq_.end(), [&](const Out& o) { return now - o.enqMs > policy_.frameTtlMs; }), txq_.end());
  dropped_ += before - static_cast<uint32_t>(txq_.size());
  for (size_t i = 0; i < slots_.size(); i++) {
    Slot& s = slots_[i];
    float d = duty(s);
    if (!s.tokensInit) { s.tokensInit = true; s.lastTokenMs = now; s.tokens = d * 60.f + 1.f; }
    if (d < 1.f) { s.tokens = std::min(d * 60.f + 1.f, s.tokens + d * static_cast<float>(now - s.lastTokenMs) / 1000.f); }
    s.lastTokenMs = now;
    if (!s.r->isOpen()) continue;
    for (auto& o : txq_) {
      if (o.sentMask & (1u << i)) continue;
      if (o.frame.size() > s.r->maxFrame()) { o.sentMask |= (1u << i); continue; }
      float air = s.r->airtimeSeconds(o.frame.size());
      if (d < 1.f && air > s.tokens) continue;        // wait for budget; frame stays queued until its TTL
      if (s.r->send(o.frame)) { if (d < 1.f) s.tokens -= air; }
      o.sentMask |= (1u << i);
    }
  }
  txq_.erase(std::remove_if(txq_.begin(), txq_.end(), [&](const Out& o) {
    for (size_t i = 0; i < slots_.size(); i++) if (slots_[i].r->isOpen() && !(o.sentMask & (1u << i))) return false;
    return !std::none_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.r->isOpen(); });
  }), txq_.end());

  notifyIfChanged();
}

void RadioManager::send(const std::vector<uint8_t>& frame, uint32_t nowMs) {
  if (frame.empty()) return;
  if (txq_.size() >= policy_.maxQueue) { txq_.erase(txq_.begin()); dropped_++; }   // drop the oldest, keep fresh news
  txq_.push_back({frame, nowMs, 0});
}

std::vector<std::vector<uint8_t>> RadioManager::takeReceived() {
  std::vector<std::vector<uint8_t>> out;
  out.swap(rx_);
  return out;
}

}  // namespace cz
