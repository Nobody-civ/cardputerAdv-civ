// Semtech SX1262 driver for the M5Stack Cap LoRa-1262 (bare radio chip on SPI, not a serial module).
// The chip preserves packet boundaries, so no link framing is needed. Detection is real: the driver
// resets the chip and reads its LoRa sync-word register (power-on value 0x1424).
#pragma once
#include <deque>
#include <string>
#include "radio.h"

namespace cz {

struct Sx1262Config {
  uint32_t freqHz = 915000000;     // US ISM 902-928 MHz. Set the band for your region!
  uint8_t sf = 8;                  // spreading factor 5..12
  uint32_t bwHz = 125000;          // 7810..500000 (standard LoRa bandwidths)
  uint8_t crDenom = 5;             // coding rate 4/5..4/8
  int8_t txPowerDbm = 14;          // -9..22
  uint16_t preamble = 8;
  bool dio2RfSwitch = false;       // Cap LoRa-1262: the antenna switch is driven by the I2C expander, not DIO2
  int8_t tcxoCode = 6;             // DIO3 powers the TCXO: 0=1.6V 1=1.7 2=1.8 3=2.2 4=2.4 5=2.7 6=3.0 7=3.3, -1 = no TCXO (M5Stack example uses 3.0 V; a WRONG value can damage a TCXO)
  uint16_t tcxoDelayMs = 5;
  bool useLdo = true;              // Cap LoRa-1262 example runs the LDO regulator, not DC-DC
  uint32_t healthEveryMs = 2000;
  size_t maxTxQueue = 4;
};

// Everything the driver needs from the host board. LinuxSx1262Bus implements it; tests use a simulated chip.
class ISx1262Bus {
 public:
  virtual ~ISx1262Bus() {}
  virtual bool exists() = 0;                                           // device nodes present?
  virtual bool open() = 0;
  virtual void close() = 0;
  virtual bool isOpen() const = 0;
  virtual bool failed() const = 0;
  virtual bool transfer(const uint8_t* tx, uint8_t* rx, size_t n) = 0; // chip-select held for the whole transfer
  virtual bool waitNotBusy(uint32_t timeoutMs) = 0;                    // BUSY pin low
  virtual void reset() = 0;                                            // pulse NRESET
  virtual bool setRfSwitch(bool on) = 0;                               // board's external antenna-switch enable
};

class Sx1262Radio : public IRadio {
 public:
  explicit Sx1262Radio(ISx1262Bus& bus, Sx1262Config cfg = Sx1262Config()) : bus_(bus), cfg_(cfg) {}
  RadioKind kind() const override { return RadioKind::Lora; }
  Probe probe() override;
  bool open() override;
  void close() override;
  bool isOpen() const override { return open_; }
  bool healthy() const override { return open_ && !failed_ && !bus_.failed(); }
  bool send(const std::vector<uint8_t>& frame) override;
  void service(uint32_t nowMs) override;
  size_t receive(std::vector<std::vector<uint8_t>>& out) override;
  float airtimeSeconds(size_t len) const override;
  const std::string& lastError() const { return err_; }
  size_t crcErrors() const { return crcErrors_; }
  size_t txDone() const { return txDone_; }
  std::string diagnose();          // status byte, IRQ flags and device-error flags, for hardware bring-up

 private:
  bool write(uint8_t op, std::initializer_list<uint8_t> params);
  bool writev(uint8_t op, const std::vector<uint8_t>& params);
  bool read(uint8_t op, std::initializer_list<uint8_t> params, size_t lead, uint8_t* out, size_t olen);
  bool readSync(uint16_t& v);
  bool configure();
  bool startRx();
  bool startTx(const std::vector<uint8_t>& f, uint32_t now);
  void fail(const char* why) { failed_ = true; err_ = why; }

  ISx1262Bus& bus_;
  Sx1262Config cfg_;
  bool open_ = false, failed_ = false, txBusy_ = false;
  uint32_t txDeadlineMs_ = 0, nextHealthMs_ = 0;
  std::string err_;
  std::deque<std::vector<uint8_t>> txq_;
  std::vector<std::vector<uint8_t>> rx_;
  size_t crcErrors_ = 0, txDone_ = 0;
};

}  // namespace cz
