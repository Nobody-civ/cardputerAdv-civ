// One civilization: economy, population, research, decisions, personality.
// Pure logic: no I/O, no clock, no radio. Advance it with step().
#pragma once
#include <string>
#include "balance.h"
#include "bytes.h"
#include "rng.h"
#include "tech.h"
#include "types.h"

namespace cz {

struct Personality {
  float aggression = 0.1f;  // 0..1  drives army size and tech choices
  float greed = 0.1f;       // 0..1  drives how hard it haggles in trade
  bool dark = false;        // rare: raids other civilizations to steal resources
};

class Civilization {
 public:
  // ---- persistent state ----
  uint32_t id = 0;
  std::string name;
  uint32_t tick = 0;
  float popf = B::START_POP;
  float res[RES_COUNT] = {60.f, 20.f, 10.f, 0.f, 0.f};
  uint64_t techMask = 0;
  int8_t targetTech = -1;
  float job[J_COUNT] = {1, 0, 0, 0, 0, 0};
  Personality pers;
  uint16_t starveStreak = 0;
  bool starving = false;
  uint16_t droughtLeft = 0;
  uint8_t popMilestone = 0;
  uint16_t rebirths = 0;
  uint32_t lastRebirthTick = 0;
  bool atThreshold = false;
  float boostSci = 1.f, boostOut = 1.f, boostCap = 1.f, boostDef = 1.f;

  // ---- creation ----
  static Civilization create(Rng& rng);

  // ---- simulation ----
  // allies: number of current alliances; threatened: recently raided.
  void step(Rng& rng, EventLog& log, int allies, bool threatened);
  bool learnTech(int i, EventLog& log, bool shared);  // used by research & ally sharing
  int giftTechs(Rng& rng, EventLog& log, int n);      // learn up to n of the next technologies at once (gifts, codes)

  // ---- derived values (cheap; recomputed from techMask) ----
  int eraIdx() const { return eraFromMask(techMask); }
  int techsKnown() const { return techCount(techMask); }
  int pop() const { return static_cast<int>(popf); }
  float wisdom() const;                       // 0..1, grows with knowledge
  float soldiers() const { return popf * job[J_SOLDIER]; }
  float attack() const;
  float defense() const;
  float popCap() const;
  float storageCap() const;
  float target(int r) const;                  // desired stockpile (used by decisions & trade)
  int year() const;                           // display year, tied to progress
  const char* personalityLabel() const;

  void write(ByteWriter& w) const;
  bool read(ByteReader& r);

 private:
  bool gifting_ = false;                      // transient: wording of the discovery message
  void decide(Rng& rng, bool threatened);
  void chooseTech(Rng& rng, bool threatened);
  float mul(int which) const;                 // 0 farm,1 prod,2 sci,3 atk,4 def (1 + sum%/100)
};

std::string makeName(Rng& rng);
constexpr size_t kMaxNameLen = 12;                       // also the on-air / save width
// Player-chosen names: keeps letters, digits, space, - and ', trims, collapses spaces, cuts to 12. "" if nothing usable.
std::string cleanName(const std::string& raw);

}  // namespace cz
