#pragma once

namespace cz {

struct SkyFx {
  uint8_t id = 0;
  uint32_t untilS = 0;
};

enum WonderKind : uint8_t { WONDER_FOOD = 0, WONDER_SCI = 1, WONDER_CULTURE = 2, WONDER_COMMERCE = 3, WONDER_POP = 4, WONDER_ARMY = 5, WONDER_DEFENSE = 6, WONDER_HAPPY = 7 };

struct WonderDef {
  const char* name;
  uint8_t kind;
  int percent;
  const float res[3];
};

struct WonderTotals {
  float science = 1.f, output = 1.f, capacity = 1.f, defense = 1.f;
};

inline WonderTotals wonderTotals(uint32_t mask) {
  WonderTotals t;
  if (mask & (1u << 1)) t.science *= 1.10f;   // Library of Alexandria
  if (mask & (1u << 2)) t.science *= 1.10f;   // Great Observatory
  if (mask & (1u << 3)) t.science *= 1.15f;   // University of Bologna
  if (mask & (1u << 4)) t.science *= 1.15f;   // CERN
  if (mask & (1u << 5)) t.science *= 1.20f;   // Mars Research Station
  if (mask & (1u << 0)) t.output *= 1.10f;    // Great Granary
  if (mask & (1u << 1)) t.output *= 1.10f;    // Library of Alexandria
  if (mask & (1u << 6)) t.output *= 1.15f;    // Colossus of Rhodes
  if (mask & (1u << 7)) t.output *= 1.15f;    // Trans-Siberian Railway
  if (mask & (1u << 8)) t.output *= 1.20f;    // Global Internet
  if (mask & (1u << 0)) t.capacity *= 1.10f;  // Great Granary
  if (mask & (1u << 6)) t.capacity *= 1.15f;  // Colossus of Rhodes
  if (mask & (1u << 8)) t.capacity *= 1.20f;  // Global Internet
  if (mask & (1u << 5)) t.capacity *= 1.10f;  // Mars Research Station
  if (mask & (1u << 2)) t.defense *= 1.10f;   // Great Wall
  if (mask & (1u << 3)) t.defense *= 1.10f;   // University of Bologna
  if (mask & (1u << 4)) t.defense *= 1.15f;   // CERN
  if (mask & (1u << 7)) t.defense *= 1.10f;   // Trans-Siberian Railway
  return t;
}

inline const char* wonderBonusName(uint8_t kind) {
  switch (kind) {
    case WONDER_FOOD: return "food";
    case WONDER_SCI: return "science";
    case WONDER_CULTURE: return "culture";
    case WONDER_COMMERCE: return "commerce";
    case WONDER_POP: return "population";
    case WONDER_ARMY: return "army";
    case WONDER_DEFENSE: return "defense";
    case WONDER_HAPPY: return "happiness";
    default: return "food";
  }
}

inline const WonderDef& wonderDef(uint8_t era) {
  static const WonderDef defs[] = {
    {"Great Granary", WONDER_FOOD, 10, {300.f, 0.f, 0.f}},
    {"Library of Alexandria", WONDER_SCI, 10, {200.f, 100.f, 0.f}},
    {"Great Wall", WONDER_DEFENSE, 10, {500.f, 0.f, 0.f}},
    {"University of Bologna", WONDER_SCI, 15, {400.f, 200.f, 0.f}},
    {"CERN", WONDER_SCI, 15, {600.f, 300.f, 0.f}},
    {"Mars Research Station", WONDER_SCI, 20, {800.f, 400.f, 0.f}},
    {"Colossus of Rhodes", WONDER_COMMERCE, 15, {600.f, 200.f, 0.f}},
    {"Trans-Siberian Railway", WONDER_COMMERCE, 15, {800.f, 300.f, 0.f}},
    {"Global Internet", WONDER_COMMERCE, 20, {1000.f, 500.f, 0.f}},
    {"Utopia Network", WONDER_HAPPY, 25, {1500.f, 750.f, 0.f}},
  };
  static const WonderDef none = {"", WONDER_FOOD, 0, {0.f, 0.f, 0.f}};
  return era < 10 ? defs[era] : none;
}

}  // namespace cz