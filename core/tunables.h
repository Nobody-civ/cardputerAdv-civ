// Registry of balance knobs that a signed update pack may change.
// Each has a permanent numeric id (NEVER reuse or renumber an id), the
// compile-time default, and hard bounds. A pack value outside its bounds, or
// non-finite, is rejected, so even a signed pack cannot push the simulation
// into NaN/overflow territory.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "balance.h"

namespace cz {

struct Tunable {
  uint8_t id;
  const char* name;
  float* ptr;
  float def, lo, hi;
};

#define CZ_T(ID, NAME, LO, HI) {ID, #NAME, &B::NAME, B::NAME, LO, HI}
inline const Tunable kTunables[] = {
  CZ_T(1,  GROWTH,                    0.001f, 0.03f),
  CZ_T(2,  STARVE_DEATH,              0.005f, 0.2f),
  CZ_T(3,  FARM_RATE,                 0.8f,   4.f),
  CZ_T(4,  WOOD_RATE,                 0.6f,   3.f),
  CZ_T(5,  STONE_RATE,                0.5f,   3.f),
  CZ_T(6,  METAL_RATE,                0.4f,   3.f),
  CZ_T(7,  SCI_RATE,                  0.003f, 0.05f),
  CZ_T(8,  ALLY_SCI,                  0.f,    0.3f),
  CZ_T(9,  TECH_COST_BASE,            1.f,    16.f),
  CZ_T(10, TECH_COST_GROWTH,          1.4f,   2.1f),
  CZ_T(11, TECH_COST_LATE_GROWTH,     1.1f,   1.7f),
  CZ_T(12, TECH_MATERIAL,             0.02f,  0.5f),
  CZ_T(13, TECH_MATERIAL_LATE_GROWTH, 1.0f,   1.4f),
  CZ_T(14, SHARED_TECH_COST,          0.1f,   1.f),
  CZ_T(15, BASE_WISDOM,               0.f,    0.6f),
  CZ_T(16, DROUGHT_P,                 0.f,    0.01f),
  CZ_T(17, PLAGUE_P,                  0.f,    0.005f),
  CZ_T(18, BOUNTY_P,                  0.f,    0.01f),
  CZ_T(19, DARK_AT_BIRTH_P,           0.f,    0.2f),
  CZ_T(20, DARK_DRIFT_P,              0.f,    0.02f),
  CZ_T(21, LOOT_FRACTION,             0.f,    0.3f),
  CZ_T(22, LOOT_PER_SOLDIER,          1.f,    20.f),
  CZ_T(23, MILITIA,                   0.01f,  0.5f),
  CZ_T(24, UPKEEP_WOOD,               0.f,    0.06f),
  CZ_T(25, UPKEEP_STONE,              0.f,    0.06f),
  CZ_T(26, UPKEEP_METAL,              0.f,    0.04f),
};
#undef CZ_T

constexpr size_t kTunableCount = sizeof(kTunables) / sizeof(kTunables[0]);

inline const Tunable* tunableById(uint8_t id) {
  for (const Tunable& t : kTunables) if (t.id == id) return &t;
  return nullptr;
}

// Returns false (and changes nothing) for an unknown id or an out-of-bounds / non-finite value.
inline bool setTunable(uint8_t id, float v) {
  const Tunable* t = tunableById(id);
  if (!t || !std::isfinite(v) || v < t->lo || v > t->hi) return false;
  *t->ptr = v;
  return true;
}

inline void resetTunables() { for (const Tunable& t : kTunables) *t.ptr = t.def; }

}  // namespace cz
