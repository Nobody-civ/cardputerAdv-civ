#include "civ.h"
#include <algorithm>
#include <cmath>

namespace cz {

namespace {
template <class T> T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
const int kPopMilestones[] = {25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000, 250000};
const int kNumPopMilestones = sizeof(kPopMilestones) / sizeof(int);
}  // namespace

std::string makeName(Rng& rng) {
  static const char* a[] = {"Ka", "Ur", "Mo", "Ta", "Ze", "Ru", "Sa", "Ni", "Bo", "Ha", "Lo", "Vu", "Ar", "El", "Do"};
  static const char* b[] = {"ra", "lu", "mo", "ke", "ba", "zi", "no", "ta", "su", "ri", "dun", "kar", "mir"};
  static const char* c[] = {"n", "m", "r", "s", "th", "k", "x", "a", "ia", "os"};
  std::string s = a[rng.irange(0, 14)];
  s += b[rng.irange(0, 12)];
  if (rng.chance(0.5f)) s += b[rng.irange(0, 12)];
  s += c[rng.irange(0, 9)];
  if (s.size() > 12) s.resize(12);
  return s;
}

std::string cleanName(const std::string& raw) {
  std::string out;
  for (unsigned char ch : raw) {
    bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '\'';
    if (ch == ' ' || ch == '\t') { if (!out.empty() && out.back() != ' ') out += ' '; }
    else if (ok) out += static_cast<char>(ch);
    if (out.size() >= kMaxNameLen) break;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

Civilization Civilization::create(Rng& rng) {
  Civilization c;
  c.id = rng.next() | 1u;  // never 0 (0 = broadcast)
  c.name = makeName(rng);
  if (rng.chance(B::DARK_AT_BIRTH_P)) {
    c.pers = {rng.range(0.8f, 1.f), rng.range(0.7f, 1.f), true};
  } else {
    c.pers = {rng.range(0.f, 0.2f), rng.range(0.f, 0.5f), false};
  }
  return c;
}

// ---------- derived ----------
float Civilization::mul(int which) const {
  float s = 0;
  for (int i = 0; i < TECH_COUNT; i++) {
    if (!hasTech(techMask, i)) continue;
    const TechDef& t = techDef(i);
    switch (which) {
      case 0: s += t.farm; break;
      case 1: s += t.prod; break;
      case 2: s += t.sci; break;
      case 3: s += t.atk; break;
      case 4: s += t.def; break;
    }
  }
  return 1.f + s / 100.f;
}

float Civilization::wisdom() const {
  float f = static_cast<float>(techsKnown()) / TECH_COUNT;
  return B::BASE_WISDOM + (1.f - B::BASE_WISDOM) * std::sqrt(f);
}

float Civilization::attack() const { return soldiers() * mul(3); }
float Civilization::defense() const { return (soldiers() + popf * B::MILITIA) * mul(4); }

float Civilization::popCap() const {
  float c = B::START_CAP;
  for (int i = 0; i < TECH_COUNT; i++) if (hasTech(techMask, i)) c *= 1.f + techDef(i).cap / 100.f;
  return c;
}

float Civilization::storageCap() const { return 150.f + popf * 12.f * (1.f + 0.5f * eraIdx()); }

float Civilization::target(int r) const {
  Materials m = {0, 0, 0};
  if (targetTech >= 0) m = techMaterials(targetTech);
  switch (r) {
    case FOOD:  return popf * B::FOOD_TARGET_TICKS;
    case WOOD:  return 20.f + popf * 1.5f + m.wood;
    case STONE: return 20.f + popf * 1.0f + m.stone;
    case METAL: return eraIdx() >= 1 ? 10.f + popf * 0.5f + m.metal : 0.f;
    default:    return 0.f;
  }
}

int Civilization::year() const {
  static const int start[ERA_COUNT + 1] = {-10000, -3300, -1200, -500, 500, 1400, 1760, 1950, 1995, 2050, 2110, 2170, 2200};
  int e = eraIdx();
  int inEra = 0;
  for (int i = e * 3; i < e * 3 + 3; i++) if (hasTech(techMask, i)) inEra++;
  float part = 0;
  if (targetTech >= 0 && techEra(targetTech) == e) part = clampv(res[KNOW] / techCost(targetTech), 0.f, 0.99f);
  float frac = clampv((inEra + part) / 3.f, 0.f, 1.f);
  return start[e] + static_cast<int>((start[e + 1] - start[e]) * frac);
}

const char* Civilization::personalityLabel() const {
  if (pers.dark) return "Warlike";
  if (pers.aggression > 0.15f) return "Proud";
  if (pers.greed > 0.35f) return "Shrewd";
  return "Peaceful";
}

// ---------- decisions ----------
// Better 'wisdom' => less noise and fewer misjudgements. Early tribes stumble;
// advanced civilizations allocate close to optimally.
void Civilization::decide(Rng& rng, bool threatened) {
  const float w = wisdom();
  const float pop = std::max(popf, 1.f);
  const int era = eraIdx();

  // 1) Farming: enough hands to feed everyone, adjusted by how full the granary is.
  float farmNeed = B::FOOD_PER_PERSON * 1.1f / (B::FARM_RATE * mul(0));
  float foodRatio = res[FOOD] / (pop * B::FOOD_TARGET_TICKS);
  float fFarm = farmNeed * (foodRatio < 1.f ? 1.f + 0.5f * (1.f - foodRatio) : (foodRatio > 2.f ? 0.75f : 1.f));
  if (droughtLeft) fFarm *= 1.3f;
  if (!rng.chance(0.5f + 0.5f * w)) fFarm *= rng.range(0.55f, 0.95f);  // misjudged the harvest
  fFarm = clampv(fFarm, 0.05f, 0.85f);

  // 2) Everything else by weight.
  float wt[J_COUNT] = {0};
  auto need = [&](int r) { float t = target(r); return t > 0 ? clampv(1.f - res[r] / t, 0.f, 1.f) : 0.f; };
  wt[J_WOOD]    = 0.002f + 0.7f * need(WOOD);
  wt[J_STONE]   = 0.002f + 0.7f * need(STONE);
  wt[J_METAL]   = era >= 1 ? 0.002f + 0.7f * need(METAL) : 0.f;
  wt[J_SCHOLAR] = 0.35f * (targetTech >= 0 ? 1.3f : 1.f);
  wt[J_SOLDIER] = 0.04f + 0.5f * pers.aggression + (threatened ? 0.15f : 0.f);
  float sum = 0;
  for (int j = 1; j < J_COUNT; j++) {
    if (wt[j] > 0) wt[j] *= std::max(0.15f, 1.f + (1.f - w) * rng.range(-1.2f, 1.2f));
    sum += wt[j];
  }
  float rest = 1.f - fFarm;
  job[J_FARM] = fFarm;
  for (int j = 1; j < J_COUNT; j++) job[j] = sum > 0 ? rest * wt[j] / sum : 0.f;
}

void Civilization::chooseTech(Rng& rng, bool threatened) {
  int cands[TECH_COUNT], n = 0;
  for (int i = 0; i < TECH_COUNT; i++) if (techAvailable(techMask, i)) cands[n++] = i;
  if (!n) { targetTech = -1; return; }
  float foodRatio = res[FOOD] / std::max(1.f, popf * B::FOOD_TARGET_TICKS);
  float wFarm = (starving || foodRatio < 1.f) ? 2.f : 1.f;
  float wAtk = 0.2f + pers.aggression * 2.5f;
  float wDef = threatened ? 2.f : (pers.dark ? 0.8f : 0.4f);
  int best = cands[0];
  float bestU = -1;
  for (int k = 0; k < n; k++) {
    const TechDef& t = techDef(cands[k]);
    float v = 5.f + wFarm * t.farm + 0.8f * t.prod + 1.2f * t.sci + wAtk * t.atk + wDef * t.def + 0.8f * t.cap;
    float u = v / techCost(cands[k]);
    if (u > bestU) { bestU = u; best = cands[k]; }
  }
  targetTech = static_cast<int8_t>(rng.chance(wisdom()) ? best : cands[rng.irange(0, n - 1)]);
}

// ---------- learning ----------
int Civilization::giftTechs(Rng& rng, EventLog& log, int n) {
  int got = 0;
  gifting_ = true;
  for (int k = 0; k < n; k++) {
    if (targetTech < 0) chooseTech(rng, false);
    if (targetTech < 0 || !learnTech(targetTech, log, false)) break;
    got++;
  }
  gifting_ = false;
  return got;
}

bool Civilization::learnTech(int i, EventLog& log, bool shared) {
  if (i < 0 || i >= TECH_COUNT || !techAvailable(techMask, i)) return false;
  int eraBefore = eraIdx();
  techMask |= (1ull << i);
  if (targetTech == i) targetTech = -1;
  const TechDef& t = techDef(i);
  if (gifting_) log.emitf(EventKind::Milestone, "Your people received the knowledge of %s!", t.name);
  else if (shared) log.emitf(EventKind::Alliance, "%s learned %s from an ally!", name.c_str(), t.name);
  else        log.emitf(EventKind::Milestone, "Discovered %s! (%d/%d techs)", t.name, techsKnown(), TECH_COUNT);
  int eraAfter = eraIdx();
  if (eraAfter > eraBefore) log.emitf(EventKind::Milestone, "%s enters the %s!", name.c_str(), eraName(eraAfter));
  if (!atThreshold && techMask == (1ull << TECH_COUNT) - 1ull) {
    atThreshold = true;
    log.emitf(EventKind::Milestone, "%s stands on the threshold of the Singularity!", name.c_str());
  }
  return true;
}

// ---------- the main tick ----------
void Civilization::step(Rng& rng, EventLog& log, int allies, bool threatened) {
  tick++;
  log.tick = tick;
  const int era = eraIdx();

  // random events
  if (droughtLeft) droughtLeft--;
  else if (rng.chance(B::DROUGHT_P)) { droughtLeft = 15; log.emitf(EventKind::Info, "Drought: harvests will suffer"); }
  if (popf > 20.f && rng.chance(B::PLAGUE_P)) {
    float loss = rng.range(0.06f, 0.14f);
    popf -= popf * loss;
    log.emitf(EventKind::Info, "Plague! %d%% of your people died", static_cast<int>(loss * 100));
  }
  if (rng.chance(B::BOUNTY_P)) { res[FOOD] += popf * 3.f; log.emitf(EventKind::Info, "A bountiful season"); }

  // decisions
  if (tick % B::DECISION_INTERVAL == 1) {
    if (targetTech < 0) chooseTech(rng, threatened);
    decide(rng, threatened);
  }

  // production
  const float pop = popf;
  const float farmM = mul(0) * (droughtLeft ? 0.5f : 1.f), prodM = mul(1);
  res[FOOD]  += pop * job[J_FARM]  * B::FARM_RATE  * farmM;
  res[WOOD]  += pop * job[J_WOOD]  * B::WOOD_RATE  * prodM;
  res[STONE] += pop * job[J_STONE] * B::STONE_RATE * prodM;
  if (era >= 1) res[METAL] += pop * job[J_METAL] * B::METAL_RATE * prodM;
  res[KNOW]  += pop * job[J_SCHOLAR] * B::SCI_RATE * mul(2) * (1.f + B::ALLY_SCI * std::min(allies, 3));

  // upkeep: a bigger, more advanced society needs more materials just to keep running
  const float upk = pop * (1.f + 0.5f * era);
  bool disrepair = false;
  float use[3] = {B::UPKEEP_WOOD * upk, B::UPKEEP_STONE * upk, era >= 1 ? B::UPKEEP_METAL * upk : 0.f};
  for (int k = 0; k < 3; k++) {
    int r = WOOD + k;
    if (res[r] < use[k]) { res[r] = 0; if (k < 2) disrepair = true; }  // can't keep up with wood/stone repairs
    else res[r] -= use[k];
  }

  // food & population
  float need = pop * B::FOOD_PER_PERSON;
  if (res[FOOD] >= need) {
    res[FOOD] -= need;
    if (starving) { starving = false; log.emitf(EventKind::Info, "The famine has ended"); }
    starveStreak = 0;
    float room = std::max(0.f, 1.f - pop / popCap());
    bool wellFed = res[FOOD] > pop * 3.f;
    popf += popf * B::GROWTH * room * (wellFed ? 1.f : 0.4f) * (disrepair ? 0.5f : 1.f);
  } else {
    float frac = (need - res[FOOD]) / need;
    res[FOOD] = 0;
    popf -= popf * B::STARVE_DEATH * frac;
    if (starveStreak < 65535) starveStreak++;
    if (!starving && starveStreak >= 3) { starving = true; log.emitf(EventKind::Danger, "Famine! Your people are starving"); }
  }
  res[FOOD] *= B::FOOD_SPOIL;

  // storage limits (surplus is wasted, which is what makes trade worthwhile)
  float cap = storageCap();
  for (int r = FOOD; r <= METAL; r++) if (res[r] > cap) res[r] = cap;

  // survivors always rebuild
  if (popf < B::MIN_POP) {
    popf = B::MIN_POP;
    rebirths++;
    if (tick - lastRebirthTick > 200 || rebirths == 1)
      log.emitf(EventKind::Danger, "Only a handful survive... they begin to rebuild");
    lastRebirthTick = tick;
  }

  // research: pay up front when affordable
  if (targetTech >= 0) {
    int i = targetTech;
    Materials m = techMaterials(i);
    if (res[KNOW] >= techCost(i) && res[WOOD] >= m.wood && res[STONE] >= m.stone && res[METAL] >= m.metal) {
      res[KNOW] -= techCost(i); res[WOOD] -= m.wood; res[STONE] -= m.stone; res[METAL] -= m.metal;
      learnTech(i, log, false);
      chooseTech(rng, threatened);
    }
  }

  // population milestones
  while (popMilestone < kNumPopMilestones && popf >= kPopMilestones[popMilestone]) {
    log.emitf(EventKind::Milestone, "%s has grown to %d people!", name.c_str(), kPopMilestones[popMilestone]);
    popMilestone++;
  }

  // a long famine can embitter a people (rare)
  if (!pers.dark && starveStreak >= B::DARK_DRIFT_FAMINE_TICKS && rng.chance(B::DARK_DRIFT_P)) {
    pers = {rng.range(0.7f, 0.95f), rng.range(0.6f, 1.f), true};
    log.emitf(EventKind::Danger, "Hunger and bitterness turn your people to conquest...");
  }
}

// ---------- persistence ----------
void Civilization::write(ByteWriter& w) const {
  w.u32(id); w.fixedStr(name, 12); w.u32(tick); w.f32(popf);
  for (float v : res) w.f32(v);
  w.u64(techMask); w.u8(static_cast<uint8_t>(targetTech));
  for (float v : job) w.f32(v);
  w.f32(pers.aggression); w.f32(pers.greed); w.u8(pers.dark);
  w.u16(starveStreak); w.u8(starving); w.u16(droughtLeft);
  w.u8(popMilestone); w.u16(rebirths); w.u32(lastRebirthTick); w.u8(atThreshold);
}

bool Civilization::read(ByteReader& r) {
  id = r.u32(); name = r.fixedStr(12); tick = r.u32(); popf = r.f32();
  for (float& v : res) v = r.f32();
  techMask = r.u64(); targetTech = static_cast<int8_t>(r.u8());
  for (float& v : job) v = r.f32();
  pers.aggression = r.f32(); pers.greed = r.f32(); pers.dark = r.u8();
  starveStreak = r.u16(); starving = r.u8(); droughtLeft = r.u16();
  popMilestone = r.u8(); rebirths = r.u16(); lastRebirthTick = r.u32(); atThreshold = r.u8();
  return r.ok() && id != 0 && targetTech < TECH_COUNT;
}

}  // namespace cz
