// Redeemable codes. The app contains only a salted, truncated HASH of each valid code, so reading the source or the
// binary does not reveal any code (a code carries 80 random bits; the hash cannot be run backwards or guessed).
// Codes are typed on the Radio screen. Each code works once per save and its effect is fixed in the table.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cz {

enum class CodeKind : uint8_t { None = 0, Resources = 1, Knowledge = 2, Population = 3, Techs = 4 };

struct CodeDef {
  uint8_t hash[8];
  CodeKind kind;
  uint8_t arg;         // Resources: which one (0 food .. 3 metal)
  uint32_t amount;     // units / people / number of technologies
};

class CodeBook {
 public:
  static const CodeBook& builtin();                 // generated table (core/code_table.h)
  std::vector<CodeDef> defs;
  const CodeDef* find(const uint8_t hash[8]) const;
  void add(const std::string& code, CodeKind kind, uint8_t arg, uint32_t amount);   // tests / tools
};

// Upper-case, drops spaces and dashes, maps look-alikes (O->0, I/L->1). "" if a character is not in the code alphabet.
std::string normalizeCode(const std::string& raw);
void codeHash(const std::string& normalized, uint8_t out[8]);

// Crockford base32 (no I L O U). A 32-byte secret is 52 characters.
std::string base32Encode(const uint8_t* d, size_t n);
bool base32Decode(const std::string& normalized, uint8_t* out, size_t n);   // exactly the characters for n bytes

}  // namespace cz
