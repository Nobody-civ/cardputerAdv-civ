// Shared enums, names, and the event/alert plumbing.
// NOTE: alerts are sound-only (no vibration). The UI layer implements IAlertSink
// and maps EventKind -> a tone.
#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>

namespace cz {

enum Res : uint8_t { FOOD, WOOD, STONE, METAL, KNOW, RES_COUNT };
enum Job : uint8_t { J_FARM, J_WOOD, J_STONE, J_METAL, J_SCHOLAR, J_SOLDIER, J_COUNT };
constexpr int ERA_COUNT = 12;
constexpr int TECH_COUNT = 36;  // 3 per era; the 3rd of each era ends it (fits a 64-bit mask)

inline const char* resName(int r) {
  static const char* n[] = {"Food", "Wood", "Stone", "Metal", "Knowledge"};
  return n[r];
}
inline const char* jobName(int j) {
  static const char* n[] = {"Farming", "Woodcutting", "Quarrying", "Metalwork", "Scholars", "Warriors"};
  return n[j];
}
inline const char* eraName(int e) {
  static const char* n[] = {"Stone Age", "Bronze Age", "Iron Age", "Classical Age",
                            "Medieval Age", "Renaissance", "Industrial Age", "Modern Age",
                            "Information Age", "Space Age", "Age of Intelligence", "Pre-Singularity"};
  return n[e < 0 ? 0 : (e > ERA_COUNT - 1 ? ERA_COUNT - 1 : e)];
}

// What kind of thing happened. The app decides which kinds make noise.
enum class EventKind : uint8_t {
  Info,       // log only
  Milestone,  // era / tech / population  -> alert
  Discovery,  // new civilization found   -> alert
  Alliance,   // alliance formed / ally help -> alert
  Danger      // raid, famine, turn to conquest -> alert
};
inline bool eventAlerts(EventKind k) { return k != EventKind::Info; }

struct Event {
  EventKind kind;
  uint32_t tick;
  bool whileAway;  // happened during offline catch-up
  std::string text;
};

class IAlertSink {
 public:
  virtual ~IAlertSink() {}
  virtual void notify(const Event& e) = 0;  // called only for alerting kinds
};

class EventLog {
 public:
  std::deque<Event> events;  // most recent kMax
  IAlertSink* sink = nullptr;
  bool muteAlerts = false;   // set during offline catch-up
  uint32_t tick = 0;
  uint64_t total = 0;        // events ever emitted (lets a UI show "N new")
  static constexpr size_t kMax = 64;

  void emit(EventKind k, const std::string& text) {
    events.push_back({k, tick, muteAlerts, text});
    total++;
    if (events.size() > kMax) events.pop_front();
    if (sink && !muteAlerts && eventAlerts(k)) sink->notify(events.back());
  }
  void emitf(EventKind k, const char* fmt, ...) __attribute__((format(printf, 3, 4))) {
    char buf[160];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    emit(k, buf);
  }
};

}  // namespace cz
