// All tuning knobs in one place.
// Knobs that are `inline float` are adjustable at runtime through tunables.h
// (bounded, and only via an owner-signed update pack). Everything still
// constexpr is fixed for the life of a release.
#pragma once
namespace cz { namespace B {

// Population
constexpr float START_POP        = 12.f;
constexpr float START_CAP        = 40.f;     // carrying capacity before any tech
inline float GROWTH           = 0.006f;   // per tick, scaled by remaining room
constexpr float FOOD_PER_PERSON  = 1.0f;
constexpr float FOOD_TARGET_TICKS= 8.f;      // desired food reserve, in ticks of consumption
constexpr float FOOD_SPOIL       = 0.997f;
inline float STARVE_DEATH     = 0.04f;    // fraction of pop lost per tick at 100% shortage
constexpr float MIN_POP          = 3.f;      // a civilization never fully dies; survivors rebuild

// Work rates (units per worker per tick, before tech multipliers)
inline float FARM_RATE  = 1.6f;
inline float WOOD_RATE  = 1.2f;
inline float STONE_RATE = 1.0f;
inline float METAL_RATE = 0.8f;
inline float SCI_RATE   = 0.012f;
inline float UPKEEP_WOOD  = 0.020f;       // per person per tick, x (1 + 0.5*era)
inline float UPKEEP_STONE = 0.015f;
inline float UPKEEP_METAL = 0.010f;       // from the Bronze Age on
inline float ALLY_SCI   = 0.08f;          // +8% research per ally (max 3)

// Research
inline float TECH_COST_BASE   = 4.f;
inline float TECH_COST_GROWTH = 1.75f;
inline float TECH_COST_LATE_GROWTH     = 1.38f;  // cost growth per tech after the first 24 (Information Age onward)
inline float TECH_MATERIAL_LATE_GROWTH = 1.15f;  // materials grow slower than knowledge so storage keeps up
inline float TECH_MATERIAL    = 0.12f;    // wood/stone/metal cost as fraction of knowledge cost
inline float SHARED_TECH_COST = 0.40f;    // fraction of cost an ally pays to learn a tech from a nearby ally

// Decisions
constexpr int   DECISION_INTERVAL = 6;       // ticks
inline float BASE_WISDOM       = 0.25f;   // how good the very first tribe is at choosing (0..1)

// Random events (per tick)
inline float DROUGHT_P = 0.0015f;
inline float PLAGUE_P  = 0.0006f;
inline float BOUNTY_P  = 0.0020f;

// Personality
inline float DARK_AT_BIRTH_P = 0.04f;     // rare warlord civilizations
inline float DARK_DRIFT_P    = 0.003f;    // per tick while in a long famine
constexpr int   DARK_DRIFT_FAMINE_TICKS = 40;

// Combat
inline float MILITIA        = 0.10f;      // defence per civilian
inline float LOOT_FRACTION  = 0.12f;      // of each stockpile, on a successful raid
inline float LOOT_PER_SOLDIER = 4.f;      // carry capacity, x (1+era)

}}  // namespace cz::B
