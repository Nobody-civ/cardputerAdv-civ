// Transport abstraction. The Engine only ever sees byte frames (<= 64 B); a radio's
// job is to move them to whoever is in range. Two implementations ship:
//   LoraRadio (M5Stack LoRa unit over a serial port)   and   BleRadio (built-in Bluetooth LE).
// RadioManager (radio_manager.h) decides which are active.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cz {

enum class RadioKind : uint8_t { Lora, Ble };
inline const char* radioKindName(RadioKind k) { return k == RadioKind::Lora ? "LoRa" : "Bluetooth"; }

enum class Probe : uint8_t { Present, Absent };

class IRadio {
 public:
  virtual ~IRadio() {}
  virtual RadioKind kind() const = 0;
  virtual Probe probe() = 0;                     // is the hardware there right now? (cheap; called every few seconds while closed)
  virtual bool open() = 0;
  virtual void close() = 0;
  virtual bool isOpen() const = 0;
  virtual bool healthy() const = 0;              // false while open => the manager treats it as unplugged and fails over
  virtual size_t maxFrame() const { return 64; }
  virtual bool send(const std::vector<uint8_t>& frame) = 0;   // queue for transmission
  virtual void service(uint32_t nowMs) = 0;      // drive timers / state machines / reads (monotonic ms)
  virtual size_t receive(std::vector<std::vector<uint8_t>>& out) = 0;   // append & clear pending received frames
  virtual float airtimeSeconds(size_t frameLen) const { (void)frameLen; return 0.f; }
};

}  // namespace cz
