// Static technology tree (36 techs, 12 eras x 3). Effects are percentages.
// The last era, Pre-Singularity, is the endgame: finishing it means the
// civilization stands on the threshold of the Singularity.
#pragma once
#include <cmath>
#include <cstdint>
#include "balance.h"
#include "types.h"

namespace cz {

struct TechDef { const char* name; int16_t farm, prod, sci, atk, def, cap; };

inline const TechDef& techDef(int i) {
  static const TechDef t[TECH_COUNT] = {
    // name                       farm prod sci atk def cap
    {"Fire",                        10,   0, 10,   0, 10,  30},
    {"Stone Tools",                 15,  40,  0,  30,  0,   0},
    {"Agriculture",                 80,   0,  0,   0,  0,  80},   // ends Stone Age
    {"Pottery",                     10,  10, 10,   0,  0,  30},
    {"Bronze Working",               0,  40,  0,  60, 20,   0},
    {"Writing",                      0,   0, 80,   0,  0,  25},   // ends Bronze Age
    {"Masonry",                      0,  20,  0,   0, 60,  40},
    {"Iron Working",                 0,  40,  0,  80, 20,   0},
    {"Currency",                     0,  20, 25,   0,  0,  40},   // ends Iron Age
    {"Philosophy",                   0,   0, 50,   0,  0,  10},
    {"Engineering",                  0,  40,  0,   0, 30,  40},
    {"Law",                          0,   0, 20,   0,  0,  60},   // ends Classical
    {"Feudalism",                   30,   0,  0,  30, 20,  30},
    {"Castles",                      0,   0,  0,   0,100,  20},
    {"Universities",                 0,   0,100,   0,  0,  30},   // ends Medieval
    {"Printing Press",               0,   0, 50,   0,  0,  30},
    {"Gunpowder",                    0,   0,  0, 150, 40,   0},
    {"Navigation",                  20,  30,  0,   0,  0,  50},   // ends Renaissance
    {"Steam Power",                 30, 100,  0,   0,  0,  40},
    {"Railroads",                    0,  60,  0,   0,  0,  60},
    {"Electricity",                  0,  50, 60,   0,  0,  40},   // ends Industrial
    {"Mass Production",             80,  80,  0,   0,  0,  50},
    {"Computers",                    0,   0,150, 100,100,  30},
    {"Internet",                     0,   0,100,   0,  0,  30},   // ends Modern
    {"Satellites",                  20,  20, 30,   0,  0,  20},   // Information Age
    {"Robotics",                    40, 120,  0,  60, 40,  20},
    {"Biotechnology",              120,   0, 40,   0,  0,  40},   // ends Information
    {"Fusion Power",                 0, 150,  0,   0,  0,  30},   // Space Age
    {"Orbital Habitats",             0,  40,  0,   0, 60,  60},
    {"Nanotechnology",              60, 100, 60, 100,100,  30},   // ends Space
    {"Machine Learning",             0,  50,150,   0,  0,  20},   // Age of Intelligence
    {"Quantum Computing",            0,   0,200,   0,  0,  20},
    {"Artificial General Intelligence",0,100,250,  0,  0,  30},   // ends Age of Intelligence
    {"Neural Interfaces",            0,   0,150,   0,  0,  20},   // Pre-Singularity
    {"Mind Uploading",               0, 100,200,   0,  0,  80},
    {"Recursive Self-Improvement",   0,   0,300,   0,  0,   0},   // ends the game: the threshold
  };
  return t[i];
}

constexpr int kEarlyTechs = 24;  // techs before the late-game cost curve takes over

inline int techEra(int i) { return i / 3; }
inline bool techEndsEra(int i) { return i % 3 == 2; }
inline bool hasTech(uint64_t mask, int i) { return (mask >> i) & 1ull; }
inline int techCount(uint64_t mask) { return __builtin_popcountll(mask); }

inline float techCost(int i) {
  if (i < kEarlyTechs) return B::TECH_COST_BASE * std::pow(B::TECH_COST_GROWTH, static_cast<float>(i));
  return B::TECH_COST_BASE * std::pow(B::TECH_COST_GROWTH, static_cast<float>(kEarlyTechs - 1)) *
         std::pow(B::TECH_COST_LATE_GROWTH, static_cast<float>(i - (kEarlyTechs - 1)));
}

struct Materials { float wood, stone, metal; };
inline Materials techMaterials(int i) {
  float base = i < kEarlyTechs ? techCost(i)
             : techCost(kEarlyTechs - 1) * std::pow(B::TECH_MATERIAL_LATE_GROWTH, static_cast<float>(i - (kEarlyTechs - 1)));
  float m = base * B::TECH_MATERIAL;
  return {m, m, techEra(i) >= 1 ? m : 0.f};  // metal needed from the Bronze Age on
}

inline int eraFromMask(uint64_t mask) {
  int n = 0;
  for (int i = 2; i < TECH_COUNT; i += 3) if (hasTech(mask, i)) n++;
  return n > ERA_COUNT - 1 ? ERA_COUNT - 1 : n;
}

inline bool techAvailable(uint64_t mask, int i) {
  if (hasTech(mask, i)) return false;
  if (techEra(i) > eraFromMask(mask)) return false;
  if (techEndsEra(i) && !(hasTech(mask, i - 1) && hasTech(mask, i - 2))) return false;
  return true;
}

}  // namespace cz
