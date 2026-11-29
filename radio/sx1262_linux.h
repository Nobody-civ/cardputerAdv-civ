// Linux host binding for the Cap LoRa-1262: spidev + GPIO character device (v1 uAPI) + i2c-dev.
// UNTESTED ON HARDWARE. Pin numbers are BCM GPIO numbers on /dev/gpiochip0. Defaults come from the
// CardputerZero EXT 2.54-14P header table; BUSY/NRESET/IRQ assignments and the I2C expander
// address are best guesses and MUST be checked against the Cap's schematic. Override via a
// key=value file (see loadConfigFile).
#pragma once
#include <string>
#include "sx1262.h"

namespace cz {

struct Sx1262Pins {
  std::string spiDev = "/dev/spidev0.1";   // SPI0 with CS1 = GPIO7 (header pin 13)
  std::string gpioChip = "/dev/gpiochip0";
  int busyGpio = 22;                       // UNCONFIRMED (22 or 23); -1 = not wired: the driver then just waits 2 ms per command
  int resetGpio = -1;                      // -1 = no hardware reset. Do NOT use GPIO26: other Caps use it as a power-enable pin
  int irqGpio = -1;                        // unused: the driver polls IRQ status over SPI
  std::string i2cDev = "/dev/i2c-1";       // I2C1 = GPIO2/GPIO3 (header pins 8/10)
  int i2cAddr = 0x43;                      // PI4IOE5V6408 (0x43, or 0x44 when ADDR is high) - GUESS
  int rfSwitchBit = 0;                     // expander P0 -> FM8625H antenna switch (from M5Stack docs)
  std::string hatPowerPath = "/sys/class/leds/ext_5v_out/brightness";   // CardputerZero: HIGH powers the EXT header 5V rail (confirmed on hardware)
  uint32_t spiHz = 2000000;
  std::string gpsDev = "/dev/ttyAMA0";     // header UART GPIO14/15, 115200 8N1 (feeds NmeaParser)
};

// Reads lines like "busy_gpio = 22". Unknown keys are reported in `err`. Returns false on I/O or parse error.
// strict=false ignores keys it does not know (the file may also hold app settings); a missing file is then not an error.
bool loadPinConfig(const std::string& path, Sx1262Pins& pins, Sx1262Config& cfg, std::string& err, bool strict = true);
bool parsePinConfig(const std::string& text, Sx1262Pins& pins, Sx1262Config& cfg, std::string& err, bool strict = true);

class LinuxSx1262Bus : public ISx1262Bus {
 public:
  explicit LinuxSx1262Bus(Sx1262Pins p = Sx1262Pins()) : p_(p) {}
  ~LinuxSx1262Bus() override { close(); }
  bool exists() override;
  bool open() override;
  void close() override;
  bool isOpen() const override { return spi_ >= 0; }
  bool failed() const override { return failed_; }
  bool transfer(const uint8_t* tx, uint8_t* rx, size_t n) override;
  bool waitNotBusy(uint32_t timeoutMs) override;
  void reset() override;
  bool setRfSwitch(bool on) override;
  bool powerOn();                           // switch the EXT header 5V rail on (idempotent)
  void powerOff();                          // call at app exit; never done automatically (probes open/close often)

 private:
  bool openLine(int gpio, bool output, int initial, int& fd);
  Sx1262Pins p_;
  int spi_ = -1, busyFd_ = -1, resetFd_ = -1;
  bool failed_ = false, powered_ = false;
};

}  // namespace cz
