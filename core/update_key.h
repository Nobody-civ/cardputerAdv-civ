// The OWNER'S PUBLIC KEY. Only packs signed by the matching private key are accepted.
//
// All zeros = update packs are DISABLED (the safe default for a fresh checkout).
// To enable them:
//   1. On YOUR computer:   python3 tools/czsign.py keygen
//   2. Paste the printed 32-byte public key below.  KEEP czupdate.key PRIVATE AND BACKED UP.
//      Anyone who gets that file can push updates to every device; if you lose it you can
//      never sign another pack (you would have to ship a new app release with a new key).
//   3. Rebuild and publish the app.
#pragma once
#include <cstdint>

namespace cz {
constexpr uint8_t kUpdatePublicKey[32] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
}  // namespace cz
