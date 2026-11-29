// A sealed blob: data encrypted and authenticated with a key derived from a secret that is NOT in the app.
// The app ships only ciphertext, so analysing the source or binary shows an opaque block of bytes and a generic
// decoder; the contents only exist in memory after the right secret has been entered.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cz {

std::vector<uint8_t> sealBlob(const std::vector<uint8_t>& plain, const uint8_t secret[32]);
bool unsealBlob(const uint8_t* blob, size_t n, const uint8_t secret[32], std::vector<uint8_t>& plain);   // false if wrong secret / tampered

// Optional extra content carried in a sealed block; present in memory only after the right secret is supplied.
struct SealedEra {
  bool active = false;
  std::string name, year;
  std::vector<std::string> lines;      // text shown on activation
  std::vector<uint8_t> script;         // scene program for drawScript()
};
std::vector<uint8_t> packSealedEra(const SealedEra& e);
bool parseSealedEra(const std::vector<uint8_t>& plain, SealedEra& out);

}  // namespace cz
