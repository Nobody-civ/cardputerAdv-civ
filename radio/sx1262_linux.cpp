#include "sx1262_linux.h"
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

namespace cz {

static void sleepUs(int us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
static uint32_t monoMs() { return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

bool LinuxSx1262Bus::exists() {
  struct stat st;
  return ::stat(p_.spiDev.c_str(), &st) == 0 && ::stat(p_.gpioChip.c_str(), &st) == 0;
}

bool LinuxSx1262Bus::openLine(int gpio, bool output, int initial, int& fd) {
  int chip = ::open(p_.gpioChip.c_str(), O_RDWR | O_CLOEXEC);
  if (chip < 0) return false;
  gpiohandle_request rq;
  std::memset(&rq, 0, sizeof rq);
  rq.lineoffsets[0] = static_cast<uint32_t>(gpio);
  rq.lines = 1;
  rq.flags = output ? GPIOHANDLE_REQUEST_OUTPUT : GPIOHANDLE_REQUEST_INPUT;
  rq.default_values[0] = static_cast<uint8_t>(initial);
  std::strncpy(rq.consumer_label, "cardputer-civ", sizeof rq.consumer_label - 1);
  int r = ::ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &rq);
  ::close(chip);
  if (r < 0) return false;
  fd = rq.fd;
  return true;
}

static bool writeText(const std::string& path, const char* text) {
  int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) return false;
  ssize_t n = ::write(fd, text, std::strlen(text));
  ::close(fd);
  return n == static_cast<ssize_t>(std::strlen(text));
}

bool LinuxSx1262Bus::powerOn() {
  if (p_.hatPowerPath.empty()) return true;
  if (powered_) return true;
  if (!writeText(p_.hatPowerPath, "1")) return false;
  sleepUs(200000);                                    // let the Cap's rails and the radio start up
  powered_ = true;
  return true;
}

void LinuxSx1262Bus::powerOff() {
  if (!p_.hatPowerPath.empty() && powered_) writeText(p_.hatPowerPath, "0");
  powered_ = false;
}

bool LinuxSx1262Bus::open() {
  if (spi_ >= 0) return true;
  failed_ = false;
  if (!powerOn()) return false;
  int fd = ::open(p_.spiDev.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) return false;
  uint8_t mode = SPI_MODE_0, bits = 8;
  uint32_t hz = p_.spiHz;
  if (::ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 || ::ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 || ::ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0) { ::close(fd); return false; }
  bool lines = (p_.busyGpio < 0 || openLine(p_.busyGpio, false, 0, busyFd_)) && (p_.resetGpio < 0 || openLine(p_.resetGpio, true, 1, resetFd_));
  if (!lines) {
    ::close(fd);
    if (busyFd_ >= 0) ::close(busyFd_);
    if (resetFd_ >= 0) ::close(resetFd_);
    busyFd_ = resetFd_ = -1;
    return false;
  }
  spi_ = fd;
  return true;
}

void LinuxSx1262Bus::close() {
  if (spi_ >= 0) ::close(spi_);
  if (busyFd_ >= 0) ::close(busyFd_);
  if (resetFd_ >= 0) ::close(resetFd_);
  spi_ = busyFd_ = resetFd_ = -1;
}

bool LinuxSx1262Bus::transfer(const uint8_t* tx, uint8_t* rx, size_t n) {
  if (spi_ < 0) return false;
  spi_ioc_transfer t;
  std::memset(&t, 0, sizeof t);
  t.tx_buf = reinterpret_cast<uintptr_t>(tx);
  t.rx_buf = reinterpret_cast<uintptr_t>(rx);
  t.len = static_cast<uint32_t>(n);
  t.speed_hz = p_.spiHz;
  t.bits_per_word = 8;
  if (::ioctl(spi_, SPI_IOC_MESSAGE(1), &t) < 0) { failed_ = true; return false; }
  return true;
}

bool LinuxSx1262Bus::waitNotBusy(uint32_t timeoutMs) {
  if (busyFd_ < 0) { sleepUs(2000); return true; }   // BUSY not wired: give the chip time instead
  uint32_t start = monoMs();
  for (;;) {
    gpiohandle_data d;
    std::memset(&d, 0, sizeof d);
    if (::ioctl(busyFd_, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &d) < 0) { failed_ = true; return false; }
    if (!d.values[0]) return true;
    if (monoMs() - start > timeoutMs) return false;
    sleepUs(50);
  }
}

void LinuxSx1262Bus::reset() {
  if (resetFd_ < 0) { sleepUs(5000); return; }        // no reset line: the chip is already in standby after power-up
  gpiohandle_data d;
  std::memset(&d, 0, sizeof d);
  d.values[0] = 0; ::ioctl(resetFd_, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d);
  sleepUs(2000);
  d.values[0] = 1; ::ioctl(resetFd_, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d);
  waitNotBusy(100);
}

bool LinuxSx1262Bus::setRfSwitch(bool on) {
  // PI4IOE5V6408 8-bit I/O expander: 0x03 direction (1=output), 0x05 output level, 0x07 output hi-Z (0=driven).
  int fd = ::open(p_.i2cDev.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) return false;
  bool ok = ::ioctl(fd, I2C_SLAVE, p_.i2cAddr) >= 0;
  uint8_t bit = static_cast<uint8_t>(1u << p_.rfSwitchBit);
  auto rd = [&](uint8_t reg, uint8_t& v) { return ::write(fd, &reg, 1) == 1 && ::read(fd, &v, 1) == 1; };
  auto wr = [&](uint8_t reg, uint8_t v) { uint8_t b[2] = {reg, v}; return ::write(fd, b, 2) == 2; };
  uint8_t dir = 0, hiz = 0, out = 0;
  ok = ok && rd(0x03, dir) && rd(0x07, hiz) && rd(0x05, out);
  if (ok) {
    out = on ? (out | bit) : (out & static_cast<uint8_t>(~bit));
    ok = wr(0x05, out) && wr(0x07, hiz & static_cast<uint8_t>(~bit)) && wr(0x03, dir | bit);
  }
  ::close(fd);
  return ok;
}

// ------------------------------------------------------------------ config file
bool parsePinConfig(const std::string& text, Sx1262Pins& p, Sx1262Config& c, std::string& err, bool strict) {
  std::istringstream in(text);
  std::string line;
  int ln = 0;
  while (std::getline(in, line)) {
    ln++;
    size_t h = line.find('#'); if (h != std::string::npos) line.erase(h);
    size_t eq = line.find('=');
    auto trim = [](std::string s) { size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r"); return a == std::string::npos ? std::string() : s.substr(a, b - a + 1); };
    std::string k = trim(line.substr(0, eq == std::string::npos ? line.size() : eq));
    if (k.empty() && eq == std::string::npos) continue;
    if (eq == std::string::npos) { if (!strict) continue; err = "line " + std::to_string(ln) + ": expected key = value"; return false; }
    std::string v = trim(line.substr(eq + 1));
    long n = std::strtol(v.c_str(), nullptr, 0);
    if (k == "spi_dev") p.spiDev = v;
    else if (k == "gpio_chip") p.gpioChip = v;
    else if (k == "busy_gpio") p.busyGpio = static_cast<int>(n);
    else if (k == "reset_gpio") p.resetGpio = static_cast<int>(n);
    else if (k == "i2c_dev") p.i2cDev = v;
    else if (k == "i2c_addr") p.i2cAddr = static_cast<int>(n);
    else if (k == "rf_switch_bit") p.rfSwitchBit = static_cast<int>(n);
    else if (k == "spi_hz") p.spiHz = static_cast<uint32_t>(n);
    else if (k == "gps_dev") p.gpsDev = v;
    else if (k == "hat_power_path") p.hatPowerPath = v;
    else if (k == "freq_hz") c.freqHz = static_cast<uint32_t>(n);
    else if (k == "sf") c.sf = static_cast<uint8_t>(n);
    else if (k == "bw_hz") c.bwHz = static_cast<uint32_t>(n);
    else if (k == "tx_power_dbm") c.txPowerDbm = static_cast<int8_t>(n);
    else if (k == "dio2_rf_switch") c.dio2RfSwitch = n != 0;
    else if (k == "tcxo_code") c.tcxoCode = static_cast<int8_t>(n);
    else if (k == "use_ldo") c.useLdo = n != 0;
    else if (strict) { err = "line " + std::to_string(ln) + ": unknown key '" + k + "'"; return false; }
  }
  if (p.rfSwitchBit < 0 || p.rfSwitchBit > 7 || c.sf < 5 || c.sf > 12 || c.freqHz < 150000000 || c.freqHz > 960000000 || c.txPowerDbm < -9 || c.txPowerDbm > 22 || c.tcxoCode < -1 || c.tcxoCode > 7) { err = "value out of range"; return false; }
  return true;
}

bool loadPinConfig(const std::string& path, Sx1262Pins& p, Sx1262Config& c, std::string& err, bool strict) {
  std::ifstream f(path);
  if (!f) { if (!strict) return true; err = "cannot read " + path; return false; }
  std::stringstream ss; ss << f.rdbuf();
  return parsePinConfig(ss.str(), p, c, err, strict);
}

}  // namespace cz
