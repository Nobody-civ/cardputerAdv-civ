// Headless world: N civilizations, a fake radio, scripted encounters.
//   ./build/sim_demo [days=20] [seed=100] [-v]      (-v also prints Info events)
// Time: 1 economy tick = 60 s, diplomacy polled every 5 s.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include "../core/engine.h"

using namespace cz;

static const uint32_t kStart = 1700000000u;
static uint32_t g_now = kStart;
static bool g_verbose = false;

struct PrintSink : IAlertSink {
  std::string name;
  static const char* tag(EventKind k) {
    switch (k) { case EventKind::Milestone: return "MILESTONE"; case EventKind::Discovery: return "DISCOVERY";
                 case EventKind::Alliance: return "ALLIANCE "; case EventKind::Danger: return "DANGER   "; default: return "info     "; }
  }
  void notify(const Event& e) override {
    // Quiet by default: skip individual techs and population milestones (use -v to see them).
    bool minor = e.kind == EventKind::Milestone && e.text.find("enters") == std::string::npos &&
                 e.text.find("Singularity") == std::string::npos && e.text.find("Raid") == std::string::npos;
    if (minor && !g_verbose) return;
    std::printf("[day %5.2f] %-12s %s  %s\n", (g_now - kStart) / 86400.0, name.c_str(), tag(e.kind), e.text.c_str());
  }
};

int main(int argc, char** argv) {
  int days = 20; uint32_t baseSeed = 100;
  int pos = 0;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "-v")) g_verbose = true;
    else if (pos == 0) { days = std::atoi(argv[i]); pos++; }
    else if (pos == 1) { baseSeed = std::atoi(argv[i]); pos++; }
  }
  const int N = 5;
  std::vector<std::unique_ptr<Engine>> civs;
  std::vector<PrintSink> sinks(N);
  for (int i = 0; i < N; i++) {
    civs.emplace_back(new Engine(baseSeed + i));
    civs[i]->civ.pers.dark = false;            // keep the cast predictable...
    civs[i]->civ.pers = {0.05f, 0.1f, false};
  }
  civs[N - 1]->civ.pers = {0.95f, 0.9f, true};  // ...except one warlord
  for (int i = 0; i < N; i++) { sinks[i].name = civs[i]->civ.name; civs[i]->log.sink = &sinks[i]; }
  std::printf("Cast:\n");
  for (int i = 0; i < N; i++) std::printf("  %d. %-12s %s\n", i, civs[i]->civ.name.c_str(), civs[i]->civ.personalityLabel());
  std::printf("\n");

  bool inRange[N][N] = {};
  Rng world(baseSeed * 31 + 7);
  const uint32_t totalTicks = days * 1440;
  uint32_t meetingEnds[N][N] = {};
  int raidsSeen = 0, tradesSeen = 0;
  uint64_t seen[N] = {};

  for (uint32_t t = 0; t < totalTicks; t++) {
    // --- scripted encounters ---
    if (t % 180 == 0) { int a = 0, b = 1; meetingEnds[a][b] = t + 6; inRange[a][b] = inRange[b][a] = true; }  // close neighbours
    if (t % 240 == 7) {                                                                                      // random pair
      int a = world.irange(0, N - 1), b = world.irange(0, N - 1);
      if (a != b) { meetingEnds[a][b] = meetingEnds[b][a] = t + 6; inRange[a][b] = inRange[b][a] = true; }
    }
    for (int a = 0; a < N; a++) for (int b = 0; b < N; b++)
      if (inRange[a][b] && t >= meetingEnds[a][b] && t >= meetingEnds[b][a]) inRange[a][b] = inRange[b][a] = false;

    // --- one minute of world time ---
    for (int s = 0; s < 60; s += 5) {
      g_now = kStart + t * 60 + s;
      for (int i = 0; i < N; i++) {
        civs[i]->poll(g_now);
        for (auto& fr : civs[i]->takeOutbox())
          for (int j = 0; j < N; j++) if (j != i && inRange[i][j]) civs[j]->onPacket(fr.data(), fr.size(), g_now);
      }
    }
    for (int i = 0; i < N; i++) civs[i]->tick();

    for (int i = 0; i < N; i++) {                       // count new Info events of interest
      uint64_t fresh = civs[i]->log.total - seen[i];
      seen[i] = civs[i]->log.total;
      size_t n = civs[i]->log.events.size();
      for (uint64_t k = 0; k < fresh && k < n; k++) {
        const std::string& tx = civs[i]->log.events[n - 1 - k].text;
        if (tx.rfind("Traded", 0) == 0) tradesSeen++;
      }
    }
  }
  (void)raidsSeen;

  std::printf("\n=== After %d days ===\n", days);
  std::printf("%-12s %-10s %-14s %6s %5s %5s %6s %6s  %s\n", "Civ", "Nature", "Era", "Pop", "Techs", "Allies", "Met", "Year", "Stock F/W/S/M");
  for (int i = 0; i < N; i++) {
    Civilization& c = civs[i]->civ;
    std::printf("%-12s %-10s %-14s %6d %2d/%-2d %5d %6zu %6d  %.0f/%.0f/%.0f/%.0f\n", c.name.c_str(), c.personalityLabel(), eraName(c.eraIdx()),
                c.pop(), c.techsKnown(), TECH_COUNT, civs[i]->dip.allyCount(), civs[i]->dip.peers.size(), c.year(),
                c.res[FOOD], c.res[WOOD], c.res[STONE], c.res[METAL]);
  }
  std::printf("Trades completed (counted per side): %d\n", tradesSeen);
  return 0;
}
