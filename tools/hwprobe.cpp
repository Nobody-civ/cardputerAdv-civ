// hwprobe - read-only(ish) hardware check for the Cap LoRa-1262 on a CardputerZero.
// Phase 1 (default) only READS: lists device nodes, reads I2C responders, reads candidate BUSY pins as
// INPUTS, reads the SX1262 sync-word register over SPI, listens to the GPS UART.
// --find-busy sends two harmless commands to the radio and watches candidate pins as inputs.
// --radio-selftest runs the real driver (switches the header power on, configures the radio, sends beacons).
// Phase 2 (only with --reset N): pulses GPIO N low->high as an output. Pass it only for a pin you have
// confirmed is the Cap's NRESET.
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "../radio/gps.h"
#include "../radio/ble_hci.h"
#include "../radio/sx1262.h"
#include "../radio/sx1262_linux.h"
#include "../core/protocol.h"

static void ms(int n) { std::this_thread::sleep_for(std::chrono::milliseconds(n)); }
static bool has(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0; }

static int gpioLine(int gpio, bool out, int val) {
  int chip = ::open("/dev/gpiochip0", O_RDWR | O_CLOEXEC);
  if (chip < 0) return -1;
  gpiohandle_request rq; std::memset(&rq, 0, sizeof rq);
  rq.lineoffsets[0] = static_cast<uint32_t>(gpio); rq.lines = 1;
  rq.flags = out ? GPIOHANDLE_REQUEST_OUTPUT : GPIOHANDLE_REQUEST_INPUT;
  rq.default_values[0] = static_cast<uint8_t>(val);
  std::strncpy(rq.consumer_label, "hwprobe", sizeof rq.consumer_label - 1);
  int r = ::ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &rq);
  ::close(chip);
  return r < 0 ? -1 : rq.fd;
}
static int gpioRead(int fd) { gpiohandle_data d; std::memset(&d, 0, sizeof d); return ::ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &d) < 0 ? -1 : d.values[0]; }

static bool spiXfer(const std::string& dev, const std::vector<uint8_t>& tx, std::vector<uint8_t>& rx) {
  int fd = ::open(dev.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) return false;
  uint8_t mode = SPI_MODE_0, bits = 8; uint32_t hz = 1000000;
  ::ioctl(fd, SPI_IOC_WR_MODE, &mode); ::ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits); ::ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz);
  rx.assign(tx.size(), 0);
  spi_ioc_transfer t; std::memset(&t, 0, sizeof t);
  t.tx_buf = reinterpret_cast<uintptr_t>(tx.data()); t.rx_buf = reinterpret_cast<uintptr_t>(rx.data()); t.len = static_cast<uint32_t>(tx.size()); t.speed_hz = hz; t.bits_per_word = 8;
  bool ok = ::ioctl(fd, SPI_IOC_MESSAGE(1), &t) >= 0;
  ::close(fd);
  return ok;
}
static void readSync(const std::string& spi, const char* label) {
  std::vector<uint8_t> rx;
  if (!spiXfer(spi, {0x1D, 0x07, 0x40, 0x00, 0x00, 0x00}, rx)) { std::printf("  %s: SPI transfer FAILED on %s\n", label, spi.c_str()); return; }
  std::printf("  %s: raw reply =", label); for (auto b : rx) std::printf(" %02X", b);
  bool ok = rx[4] == 0x14 && rx[5] == 0x24;
  std::printf("   -> %s\n", ok ? "SX1262 FOUND (sync word 1424)" : "no SX1262 answer (expected ... 14 24)");
  std::vector<uint8_t> st;
  if (spiXfer(spi, {0xC0, 0x00}, st)) std::printf("  chip status byte = %02X (chip mode %d; 2 or 3 is normal when idle)\n", st[1], (st[1] >> 4) & 7);
}


// Which candidate pin is BUSY? The SX1262 raises BUSY for a few ms after a Calibrate command.
static void findBusy(const std::string& spi, const std::vector<int>& cands) {
  std::printf("\n[B] looking for the BUSY pin (inputs only; sends SetStandby + Calibrate to the radio)\n");
  std::vector<int> fds; for (int g : cands) fds.push_back(gpioLine(g, false, 0));
  std::vector<int> highSamples(cands.size(), 0), baseline(cands.size(), 0);
  std::vector<uint8_t> rx;
  spiXfer(spi, {0x80, 0x00}, rx); ms(20);
  for (size_t i = 0; i < fds.size(); i++) baseline[i] = fds[i] >= 0 ? gpioRead(fds[i]) : -1;
  for (int round = 0; round < 5; round++) {
    spiXfer(spi, {0x89, 0x7F}, rx);
    auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(15))
      for (size_t i = 0; i < fds.size(); i++) if (fds[i] >= 0 && gpioRead(fds[i]) == 1 && baseline[i] == 0) highSamples[i]++;
    ms(30);
  }
  for (size_t i = 0; i < cands.size(); i++) {
    if (fds[i] < 0) { std::printf("  GPIO%-3d cannot request\n", cands[i]); continue; }
    std::printf("  GPIO%-3d idle=%d, high samples during Calibrate: %d   %s\n", cands[i], baseline[i], highSamples[i],
                baseline[i] == 1 ? "(already high when idle: not BUSY - probably NRESET)" : highSamples[i] > 0 ? "<-- looks like BUSY" : "(never moved)");
    ::close(fds[i]);
  }
}

// Exercises the real driver (power, I2C antenna switch, SPI config, TX, RX) through the real Linux bus.
static void radioSelfTest(int busyPin, int resetPin, int listenSec, int tcxo) {
  using namespace cz;
  std::printf("\n[R] radio self-test with the real driver (busy=%d reset=%d, listen %d s)\n", busyPin, resetPin, listenSec);
  Sx1262Pins pins; pins.busyGpio = busyPin; pins.resetGpio = resetPin;
  LinuxSx1262Bus bus(pins);
  Sx1262Config cfg; if (tcxo >= -1) cfg.tcxoCode = static_cast<int8_t>(tcxo);
  Sx1262Radio radio(bus, cfg);
  std::printf("  probe: %s\n", radio.probe() == Probe::Present ? "PRESENT" : "absent");
  if (!radio.open()) { std::printf("  open FAILED (%s)\n", radio.lastError().c_str()); return; }
  std::printf("  open ok: chip configured, antenna switch on, receiving (TCXO code %d)\n", cfg.tcxoCode);
  std::printf("  after open: %s\n", radio.diagnose().c_str());
  uint32_t t = 0; size_t got = 0, sent = 0;
  std::vector<std::vector<uint8_t>> rx;
  for (int tick = 0; tick < listenSec * 200; tick++, t += 5) {
    if (tick % 400 == 0) { radio.send(encodeFrame(PKT_BEACON, 0xC0DE0000u + static_cast<uint32_t>(::getpid()), 0, std::vector<uint8_t>(27, 0x5A))); sent++; }
    radio.service(t);
    ms(5);
    if (radio.receive(rx)) { got += rx.size(); for (auto& f : rx) { Frame d; if (decodeFrame(f.data(), f.size(), d)) std::printf("  <- frame from node %08X\n", d.src); } rx.clear(); }
    if (!radio.healthy()) { std::printf("  radio became UNHEALTHY: %s\n", radio.lastError().c_str()); break; }
  }
  std::printf("  after test: %s\n", radio.diagnose().c_str());
  std::printf("  result: queued %zu beacons, transmissions completed by the chip: %zu, frames received: %zu, CRC errors: %zu\n", sent, radio.txDone(), got, radio.crcErrors());
  std::printf("  %s\n", radio.txDone() > 0 ? "TX path works (the chip reported TX done)." : "no TX completion seen");
  radio.close();
}


// Bluetooth LE through raw HCI. Needs root and the bluetooth service stopped.
static void bleTest(int listenSec, int dev) {
  using namespace cz;
  std::printf("\n[T] Bluetooth LE test on hci%d (listen %d s)\n", dev, listenSec);
  HciSocketTransport tr(dev);
  BleRadio radio(tr);
  bool present = radio.probe() == Probe::Present;
  std::printf("  adapter /sys/class/bluetooth/hci%d: %s\n", dev, present ? "present" : "MISSING");
  if (!present) return;
  if (!radio.open()) { std::printf("  open FAILED: %s\n", tr.error().c_str()); return; }
  uint32_t t = 0; size_t got = 0;
  std::vector<std::vector<uint8_t>> rx;
  for (int tick = 0; tick < listenSec * 100; tick++, t += 10) {
    if (tick == 100 || tick == 600) radio.send(encodeFrame(PKT_BEACON, 0xB1E00000u + static_cast<uint32_t>(::getpid()), 0, std::vector<uint8_t>(27, 0x3C)));
    radio.service(t);
    ms(10);
    if (tick == 50) std::printf("  init %s%s\n", radio.ready() ? "complete: reset, event mask, advertising + scanning set up" : "NOT complete", radio.healthy() ? "" : (" ERROR: " + radio.lastError()).c_str());
    if (radio.receive(rx)) { got += rx.size(); for (auto& f : rx) { Frame d; if (decodeFrame(f.data(), f.size(), d)) std::printf("  <- game frame from node %08X\n", d.src); } rx.clear(); }
    if (!radio.healthy()) { std::printf("  radio UNHEALTHY: %s\n", radio.lastError().c_str()); break; }
  }
  std::printf("  result: controller accepted all commands: %s; advertisements heard from anyone: %zu; game chunks heard: %zu; game frames: %zu\n",
              radio.healthy() ? "yes" : "NO", radio.advSeen(), radio.ownChunks(), got);
  std::printf("  %s\n", radio.advSeen() > 0 ? "SCANNING works (we hear other Bluetooth devices)." : "heard no advertisements at all (try again near a phone/watch, or something is wrong with scanning).");
  radio.close();
}

int main(int argc, char** argv) {
  std::string spi = "/dev/spidev0.1", i2c = "/dev/i2c-1", gps = "/dev/ttyAMA0";
  std::vector<int> busy = {22, 26, 23};
  int resetPin = -1, busyPin = -1, listenSec = 6;
  int selfReset = -1, tcxoArg = -2;
  bool doFindBusy = false, doSelfTest = false, doBle = false;
  int bleDev = 0;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--spi" && i + 1 < argc) spi = argv[++i];
    else if (a == "--i2c" && i + 1 < argc) i2c = argv[++i];
    else if (a == "--gps" && i + 1 < argc) gps = argv[++i];
    else if (a == "--reset" && i + 1 < argc) resetPin = std::atoi(argv[++i]);
    else if (a == "--find-busy") doFindBusy = true;
    else if (a == "--ble-test") doBle = true;
    else if (a == "--hci" && i + 1 < argc) bleDev = std::atoi(argv[++i]);
    else if (a == "--tcxo" && i + 1 < argc) tcxoArg = std::atoi(argv[++i]);
    else if (a == "--radio-selftest") doSelfTest = true;
    else if (a == "--busy-pin" && i + 1 < argc) busyPin = std::atoi(argv[++i]);
    else if (a == "--reset-pin" && i + 1 < argc) selfReset = std::atoi(argv[++i]);
    else if (a == "--listen" && i + 1 < argc) listenSec = std::atoi(argv[++i]);
    else if (a == "--busy" && i + 1 < argc) { busy.clear(); std::string l = argv[++i]; size_t p = 0; while (p < l.size()) { busy.push_back(std::atoi(l.c_str() + p)); size_t c = l.find(',', p); if (c == std::string::npos) break; p = c + 1; } }
    else { std::printf("usage: hwprobe [--spi DEV] [--i2c DEV] [--gps DEV] [--busy 22,26,23] [--reset N] [--find-busy] [--radio-selftest [--busy-pin N] [--reset-pin N] [--listen SEC]] [--ble-test [--hci N] [--listen SEC]]\n"); return 2; }
  }
  std::printf("== hwprobe ==  (user id %d%s)\n", static_cast<int>(::geteuid()), ::geteuid() == 0 ? "" : " - not root, some steps may fail");

  std::printf("\n[1] device nodes\n");
  for (const char* p : {"/dev/spidev0.0", "/dev/spidev0.1", "/dev/i2c-1", "/dev/i2c-0", "/dev/gpiochip0", "/dev/ttyAMA0", "/dev/ttyS0", "/dev/serial0"})
    std::printf("  %-16s %s\n", p, has(p) ? "present" : "missing");

  std::printf("\n[2] I2C responders on %s (read-only)\n", i2c.c_str());
  int fd = ::open(i2c.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) std::printf("  cannot open bus\n");
  else {
    bool any = false;
    for (int a = 0x40; a <= 0x4F; a++) {
      if (::ioctl(fd, I2C_SLAVE, a) < 0) { if (errno == EBUSY) std::printf("  0x%02X belongs to a kernel driver (skipped)\n", a); continue; }
      uint8_t reg = 0x01, v = 0;
      if (::write(fd, &reg, 1) == 1 && ::read(fd, &v, 1) == 1) { std::printf("  0x%02X answers (reg 0x01 = %02X)\n", a, v); any = true; }
    }
    if (!any) std::printf("  nothing answered in 0x40-0x4F (expected 0x43 or 0x44 for the antenna-switch chip)\n");
    ::close(fd);
  }

  std::printf("\n[3] candidate BUSY pins, read as INPUTS (idle chip should read 0)\n");
  for (int g : busy) { int f = gpioLine(g, false, 0); if (f < 0) std::printf("  GPIO%-3d cannot request\n", g); else { std::printf("  GPIO%-3d reads %d\n", g, gpioRead(f)); ::close(f); } }

  std::printf("\n[4] SX1262 over SPI (%s)\n", spi.c_str());
  readSync(spi, "read sync-word register");

  if (resetPin >= 0) {
    std::printf("\n[5] pulsing GPIO%d low->high as NRESET, then re-reading\n", resetPin);
    int f = gpioLine(resetPin, true, 1);
    if (f < 0) std::printf("  cannot request GPIO%d\n", resetPin);
    else {
      gpiohandle_data d; std::memset(&d, 0, sizeof d);
      d.values[0] = 0; ::ioctl(f, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d); ms(5);
      d.values[0] = 1; ::ioctl(f, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d); ms(50);
      readSync(spi, "after reset");
      ::close(f);
    }
  }

  if (doFindBusy) findBusy(spi, busy);
  if (doBle) bleTest(listenSec, bleDev);
  if (doSelfTest) radioSelfTest(busyPin, selfReset, listenSec, tcxoArg);

  std::printf("\n[6] GPS on %s, 115200 8N1, listening 5 s\n", gps.c_str());
  int s = ::open(gps.c_str(), O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (s < 0) std::printf("  cannot open\n");
  else {
    termios t; ::tcgetattr(s, &t); ::cfmakeraw(&t); ::cfsetispeed(&t, B115200); ::cfsetospeed(&t, B115200); t.c_cflag |= CLOCAL | CREAD; ::tcsetattr(s, TCSANOW, &t);
    cz::NmeaParser np; std::string text; uint8_t b[256];
    for (int i = 0; i < 50; i++) { ms(100); int n = static_cast<int>(::read(s, b, sizeof b)); if (n > 0) { np.feed(b, static_cast<size_t>(n), static_cast<uint32_t>(i * 100)); text.append(reinterpret_cast<char*>(b), static_cast<size_t>(n)); } }
    ::close(s);
    std::printf("  received %zu bytes\n", text.size());
    size_t shown = 0, p = 0;
    while (p < text.size() && shown < 6) { size_t e = text.find('\n', p); if (e == std::string::npos) break; std::printf("  | %s\n", text.substr(p, e - p).c_str()); p = e + 1; shown++; }
    std::printf("  fix: %s  sats=%d\n", np.fix().valid ? "VALID" : "none yet (normal indoors / cold start)", np.fix().sats);
  }
  std::printf("\n== done ==\n");
  return 0;
}
