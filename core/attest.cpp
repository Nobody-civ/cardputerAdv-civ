#include "attest.h"
#include <algorithm>
#include <cstring>
#include "ed25519.h"

namespace cz {
namespace {
uint32_t since(uint32_t now, uint32_t then) { return now >= then ? now - then : 0; }
}  // namespace

bool Attestation::enabled() const { for (int i = 0; i < 32; i++) if (pub[i]) return true; return false; }

void Attestation::clearSecret() { signer = false; std::memset(seed, 0, sizeof seed); }

void Attestation::message(const uint8_t nonce[8], uint32_t giver, uint32_t receiver, uint8_t out[20]) {
  std::memcpy(out, nonce, 8);
  for (int i = 0; i < 4; i++) { out[8 + i] = static_cast<uint8_t>(giver >> (8 * i)); out[12 + i] = static_cast<uint8_t>(receiver >> (8 * i)); }
  out[16] = 'C'; out[17] = 'Z'; out[18] = 'A'; out[19] = '1';
}

void Attestation::onBeaconFlags(uint32_t src, uint8_t flags, uint32_t nowS) {
  if (!(flags & 1) || signer || !enabled() || !send || (canReceive && !canReceive())) return;
  for (const Seen& s : seen) if (s.id == src && since(nowS, s.lastS) < giftCooldownS) return;     // already gifted recently
  for (Pending& p : pend_) if (p.id == src) { if (since(nowS, p.startS) < 30) return; p.id = 0; }   // challenge in flight
  pend_.erase(std::remove_if(pend_.begin(), pend_.end(), [](const Pending& p) { return p.id == 0; }), pend_.end());
  if (pend_.size() >= 4) pend_.erase(pend_.begin());
  Pending p; p.id = src; p.startS = nowS;
  for (int i = 0; i < 8; i += 4) { uint32_t v = rng_.next(); std::memcpy(p.nonce + i, &v, 4); }
  pend_.push_back(p);
  send(PKT_ATTEST_CHALLENGE, src, std::vector<uint8_t>(p.nonce, p.nonce + 8));
}

void Attestation::onPacket(const Frame& f, uint32_t nowS) {
  if (!send || !selfId) return;
  if (f.type == PKT_ATTEST_CHALLENGE) {
    if (!signer || f.payload.size() != 8 || (f.dst != 0 && f.dst != selfId())) return;
    for (Rate& r : rate_) if (r.id == f.src) { if (since(nowS, r.lastS) < 15) return; r.lastS = nowS; goto go; }
    if (rate_.size() >= 16) rate_.erase(rate_.begin());
    rate_.push_back({f.src, nowS});
  go:
    uint8_t msg[20]; message(f.payload.data(), selfId(), f.src, msg);
    uint8_t sig[64]; ed25519_sign(sig, msg, sizeof msg, seed);
    for (uint8_t i = 0; i < 2; i++) {
      std::vector<uint8_t> pl; pl.push_back(i); pl.insert(pl.end(), sig + 32 * i, sig + 32 * i + 32);
      send(PKT_ATTEST_RESP, f.src, pl);
    }
  } else if (f.type == PKT_ATTEST_RESP) {
    if (signer || !enabled() || (canReceive && !canReceive()) || f.payload.size() != 33 || f.payload[0] > 1 || (f.dst != 0 && f.dst != selfId())) return;
    Pending* p = nullptr; for (Pending& q : pend_) if (q.id == f.src) p = &q;
    if (!p || since(nowS, p->startS) > 60) return;
    std::memcpy(p->part[f.payload[0]], f.payload.data() + 1, 32);
    p->mask |= static_cast<uint8_t>(1u << f.payload[0]);
    if (p->mask != 3) return;
    uint8_t sig[64]; std::memcpy(sig, p->part[0], 32); std::memcpy(sig + 32, p->part[1], 32);
    uint8_t msg[20]; message(p->nonce, f.src, selfId(), msg);
    uint32_t giver = f.src;
    pend_.erase(std::remove_if(pend_.begin(), pend_.end(), [&](const Pending& q) { return q.id == giver; }), pend_.end());
    if (!ed25519_verify(sig, msg, sizeof msg, pub)) return;                                         // not genuine: ignore silently
    for (Seen& s : seen) if (s.id == giver) { if (since(nowS, s.lastS) < giftCooldownS) return; s.lastS = nowS; if (onGift) onGift(giver, nowS); return; }
    if (seen.size() >= 32) seen.erase(seen.begin());
    seen.push_back({giver, nowS});
    if (onGift) onGift(giver, nowS);
  }
}

}  // namespace cz
