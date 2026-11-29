// Owner-signed update packs ("content packs").
//
// A pack retunes balance knobs (see tunables.h) on devices that already have the app, with
// no store release. It is accepted ONLY if it carries a valid Ed25519 signature from the
// owner's private key. Code, new eras/techs and protocol changes still ship as a normal
// store release (see README "Updating the app").
//
// Wire format (little-endian), max 512 bytes:
//   "CZUP" | u8 format=1 | u32 version | u8 count | count x { u8 id, f32 value }
//        | u8 msgLen (<=80) | msg (printable ASCII) | 64-byte Ed25519 signature
// The signature covers  "CZ-UPDATE-1" || (all bytes before the signature).
//
// Semantics:
//  * A pack is a COMPLETE snapshot: every knob it does not list returns to its default.
//  * `version` must increase (anti-rollback: a replayed older pack is refused).
//  * Every value must be inside its hard bounds or the whole pack is rejected.
//  * Unknown ids are ignored (so a newer pack still works on an older app).
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cz {

constexpr size_t kPackMaxSize = 512;
constexpr uint8_t kPackFormat = 1;
constexpr const char* kPackContext = "CZ-UPDATE-1";

enum class UpdateResult { Ok, Disabled, Malformed, BadSignature, Rollback, BadValue };
const char* updateResultText(UpdateResult r);

struct UpdateInfo {
  uint32_t version = 0;
  std::string message;
  int applied = 0, ignored = 0;  // known knobs set / unknown ids skipped
};

struct ParsedPack {
  uint32_t version = 0;
  std::vector<std::pair<uint8_t, float>> entries;
  std::string message;
};

// Verifies the signature first, then parses. Never looks inside an unauthenticated pack.
UpdateResult parsePack(const uint8_t* d, size_t n, const uint8_t pk[32], ParsedPack& out);

class UpdateManager {
 public:
  UpdateManager();                              // loads kUpdatePublicKey
  void setPublicKey(const uint8_t pk[32]);      // tests / tools
  bool enabled() const;                         // false while the key is all zeros
  uint32_t version = 0;                         // highest version applied (persisted by Engine)

  // reapply=true: re-load of the already-installed pack at startup (same version is fine).
  UpdateResult apply(const uint8_t* d, size_t n, bool reapply, UpdateInfo* info = nullptr);

 private:
  uint8_t pk_[32];
};

}  // namespace cz
