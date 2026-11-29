// ISx1262Bus for the Cardputer-Adv + M5Stack Cap LoRa-1262, on the Adv's header pins.
// The same Sx1262Radio driver as the CardputerZero runs on top, with the same radio settings, so the
// two devices interoperate. Pin map from the M5Stack Cap LoRa-1262 documentation.
#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <M5Unified.h>
#include "../../radio/sx1262.h"

namespace cz {

struct AdvPins {
  int sck = 40, miso = 39, mosi = 14, nss = 5, rst = 3, busy = 6, irq = 4;   // IRQ unused: the driver polls status over SPI
  uint8_t expanderAddr = 0x43;     // PI4IOE5V6408 on the internal I2C bus (G8/G9); P0 = antenna switch
  int rfSwitchBit = 0;
  uint32_t spiHz = 2000000;
};

class AdvSx1262Bus : public ISx1262Bus {
 public:
  explicit AdvSx1262Bus(AdvPins p = AdvPins()) : p_(p) {}

  bool exists() override {                         // the expander answering on I2C is how we tell the Cap is plugged in
    return M5.In_I2C.scanID(p_.expanderAddr, 100000);  // Reduced timeout from 400ms to 100ms for faster boot
  }
  bool open() override {
    if (open_) return true;
    pinMode(p_.nss, OUTPUT); digitalWrite(p_.nss, HIGH);
    pinMode(p_.rst, OUTPUT); digitalWrite(p_.rst, HIGH);
    pinMode(p_.busy, INPUT);
    spi_.begin(p_.sck, p_.miso, p_.mosi, -1);      // chip select is done by hand (the SD card shares these wires; we do not use it)
    // Expander: P0 is an output (antenna switch), everything else left as it was; start with the switch off.
    uint8_t dir = M5.In_I2C.readRegister8(p_.expanderAddr, 0x03, 400000);
    M5.In_I2C.writeRegister8(p_.expanderAddr, 0x03, dir | (1u << p_.rfSwitchBit), 400000);
    uint8_t hiz = M5.In_I2C.readRegister8(p_.expanderAddr, 0x07, 400000);
    M5.In_I2C.writeRegister8(p_.expanderAddr, 0x07, hiz & ~(1u << p_.rfSwitchBit), 400000);
    failed_ = !setRfSwitch(false);
    open_ = !failed_;
    return open_;
  }
  void close() override {
    if (!open_) return;
    setRfSwitch(false);
    spi_.end();
    open_ = false;
  }
  bool isOpen() const override { return open_; }
  bool failed() const override { return failed_; }

  bool transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
    if (!open_ || n == 0 || n > 300) return false;
    uint8_t zeros[300];
    if (!tx) { memset(zeros, 0, n); tx = zeros; }
    uint8_t scratch[300];
    spi_.beginTransaction(SPISettings(p_.spiHz, MSBFIRST, SPI_MODE0));
    digitalWrite(p_.nss, LOW);
    spi_.transferBytes(tx, rx ? rx : scratch, n);
    digitalWrite(p_.nss, HIGH);
    spi_.endTransaction();
    return true;
  }
  bool waitNotBusy(uint32_t timeoutMs) override {
    uint32_t t0 = millis();
    while (digitalRead(p_.busy)) {
      if (millis() - t0 > timeoutMs) return false;
      delayMicroseconds(50);
    }
    return true;
  }
  void reset() override {
    digitalWrite(p_.rst, LOW); delay(2);
    digitalWrite(p_.rst, HIGH); delay(10);
  }
  bool setRfSwitch(bool on) override {
    uint8_t out = M5.In_I2C.readRegister8(p_.expanderAddr, 0x05, 400000);
    out = on ? (out | (1u << p_.rfSwitchBit)) : (out & ~(1u << p_.rfSwitchBit));
    return M5.In_I2C.writeRegister8(p_.expanderAddr, 0x05, out, 400000);
  }

 private:
  AdvPins p_;
  SPIClass spi_{FSPI};
  bool open_ = false, failed_ = false;
};

}  // namespace cz
