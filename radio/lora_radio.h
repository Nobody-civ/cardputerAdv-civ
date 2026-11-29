// LoRa over a UART module in transparent mode (bytes written are broadcast; bytes heard are
// delivered), e.g. the M5Stack Unit LoRa E220 family.
//
// DETECTION: a transparent UART module has no handshake, so software cannot sense it. The driver
// therefore relies on LoraDetect::Assume (the user's "LoRa unit attached" setting) plus the serial
// node existing and staying healthy. If the unit is unplugged from a USB serial adapter the node
// disappears / I/O fails and the manager falls back to Bluetooth.
//
// NOT suitable as-is for LoRaWAN (gateway-oriented AT-command) units.
#pragma once
#include <vector>
#include "radio.h"
#include "serial_port.h"
#include "stream_framing.h"

namespace cz {

enum class LoraDetect : uint8_t { Off, Assume };

struct LoraConfig {
  LoraDetect detect = LoraDetect::Assume;
  uint32_t airBps = 2400;        // module's air data rate; used only to estimate airtime for duty-cycle limits
  uint32_t overheadBytes = 12;   // preamble/header/CRC added by the module (estimate)
};

class LoraRadio : public IRadio {
 public:
  explicit LoraRadio(ISerialPort& port, LoraConfig cfg = LoraConfig()) : port_(port), cfg_(cfg) {}
  RadioKind kind() const override { return RadioKind::Lora; }
  Probe probe() override;
  bool open() override;
  void close() override;
  bool isOpen() const override { return open_; }
  bool healthy() const override { return open_ && !port_.failed() && port_.isOpen(); }
  bool send(const std::vector<uint8_t>& frame) override;
  void service(uint32_t nowMs) override;
  size_t receive(std::vector<std::vector<uint8_t>>& out) override;
  float airtimeSeconds(size_t len) const override { return static_cast<float>((len + 2 + cfg_.overheadBytes) * 8) / static_cast<float>(cfg_.airBps); }
  size_t noiseBytes() const { return deframer_.dropped(); }

 private:
  ISerialPort& port_;
  LoraConfig cfg_;
  StreamDeframer deframer_;
  std::vector<std::vector<uint8_t>> rx_;
  bool open_ = false;
};

}  // namespace cz
