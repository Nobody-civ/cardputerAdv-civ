#include "update.h"
#include <cmath>
#include <cstring>
#include "bytes.h"
#include "ed25519.h"
#include "tunables.h"
#include "update_key.h"

namespace cz {

const char* updateResultText(UpdateResult r) {
  switch (r) {
    case UpdateResult::Ok: return "installed";
    case UpdateResult::Disabled: return "updates are not enabled in this build";
    case UpdateResult::Malformed: return "not a valid update file";
    case UpdateResult::BadSignature: return "signature check failed";
    case UpdateResult::Rollback: return "older than what is already installed";
    case UpdateResult::BadValue: return "contains an out-of-range value";
  }
  return "?";
}

UpdateResult parsePack(const uint8_t* d, size_t n, const uint8_t pk[32], ParsedPack& out) {
  constexpr size_t kMin = 4 + 1 + 4 + 1 + 1 + 64;
  if (!d || n < kMin || n > kPackMaxSize || std::memcmp(d, "CZUP", 4) != 0) return UpdateResult::Malformed;

  // 1) authenticate before interpreting anything
  const size_t bodyLen = n - 64, ctxLen = std::strlen(kPackContext);
  std::vector<uint8_t> signedMsg(ctxLen + bodyLen);
  std::memcpy(signedMsg.data(), kPackContext, ctxLen);
  std::memcpy(signedMsg.data() + ctxLen, d, bodyLen);
  if (!ed25519_verify(d + bodyLen, signedMsg.data(), signedMsg.size(), pk)) return UpdateResult::BadSignature;

  // 2) strict parse of the authenticated body
  ByteReader r(d + 4, bodyLen - 4);
  if (r.u8() != kPackFormat) return UpdateResult::Malformed;
  out = ParsedPack();
  out.version = r.u32();
  size_t count = r.u8();
  if (count > 64) return UpdateResult::Malformed;
  bool seen[256] = {false};
  for (size_t i = 0; i < count; i++) {
    uint8_t id = r.u8();
    float v = r.f32();
    if (!r.ok() || seen[id]) return UpdateResult::Malformed;
    seen[id] = true;
    out.entries.emplace_back(id, v);
  }
  size_t msgLen = r.u8();
  if (!r.ok() || msgLen > 80 || r.remaining() != msgLen) return UpdateResult::Malformed;
  for (size_t i = 0; i < msgLen; i++) {
    uint8_t c = r.u8();
    if (c < 0x20 || c > 0x7E) return UpdateResult::Malformed;
    out.message.push_back(static_cast<char>(c));
  }
  return r.ok() ? UpdateResult::Ok : UpdateResult::Malformed;
}

UpdateManager::UpdateManager() { std::memcpy(pk_, kUpdatePublicKey, 32); }
void UpdateManager::setPublicKey(const uint8_t pk[32]) { std::memcpy(pk_, pk, 32); }
bool UpdateManager::enabled() const {
  uint8_t acc = 0;
  for (uint8_t b : pk_) acc |= b;
  return acc != 0;
}

UpdateResult UpdateManager::apply(const uint8_t* d, size_t n, bool reapply, UpdateInfo* info) {
  if (!enabled()) return UpdateResult::Disabled;
  ParsedPack p;
  UpdateResult r = parsePack(d, n, pk_, p);
  if (r != UpdateResult::Ok) return r;
  if (reapply ? p.version < version : p.version <= version) return UpdateResult::Rollback;

  // validate everything BEFORE touching any knob, so a bad pack changes nothing
  int known = 0, unknown = 0;
  for (auto& e : p.entries) {
    const Tunable* t = tunableById(e.first);
    if (!t) { unknown++; continue; }
    if (!std::isfinite(e.second) || e.second < t->lo || e.second > t->hi) return UpdateResult::BadValue;
    known++;
  }
  resetTunables();
  for (auto& e : p.entries) if (tunableById(e.first)) setTunable(e.first, e.second);
  version = p.version;
  if (info) { info->version = p.version; info->message = p.message; info->applied = known; info->ignored = unknown; }
  return UpdateResult::Ok;
}

}  // namespace cz
