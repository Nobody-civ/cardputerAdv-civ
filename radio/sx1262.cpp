#include "sx1262.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../core/protocol.h"

namespace cz {
namespace {
enum : uint8_t {
  OP_SET_STANDBY = 0x80, OP_SET_PACKET_TYPE = 0x8A, OP_SET_RF_FREQ = 0x86, OP_SET_PA_CONFIG = 0x95, OP_SET_TX_PARAMS = 0x8E,
  OP_SET_BUF_BASE = 0x8F, OP_SET_MOD_PARAMS = 0x8B, OP_SET_PKT_PARAMS = 0x8C, OP_SET_DIO_IRQ = 0x08, OP_GET_IRQ = 0x12,
  OP_CLR_IRQ = 0x02, OP_SET_RX = 0x82, OP_SET_TX = 0x83, OP_GET_RX_BUF = 0x13, OP_READ_BUF = 0x1E, OP_WRITE_BUF = 0x0E,
  OP_READ_REG = 0x1D, OP_WRITE_REG = 0x0D, OP_GET_STATUS = 0xC0, OP_DIO2_RFSW = 0x9D, OP_SET_REG_MODE = 0x96,
  OP_CALIBRATE = 0x89, OP_CALIBRATE_IMG = 0x98, OP_SET_DIO3_TCXO = 0x97, OP_GET_DEV_ERR = 0x17, OP_CLR_DEV_ERR = 0x07,
};
constexpr uint16_t REG_SYNC = 0x0740;
constexpr uint16_t IRQ_TX_DONE = 0x0001, IRQ_RX_DONE = 0x0002, IRQ_CRC_ERR = 0x0040, IRQ_TIMEOUT = 0x0200;

uint8_t bwCode(uint32_t hz) {
  static const struct { uint32_t hz; uint8_t c; } t[] = {{7810, 0x00}, {10420, 0x08}, {15630, 0x01}, {20830, 0x09}, {31250, 0x02},
                                                         {41670, 0x0A}, {62500, 0x03}, {125000, 0x04}, {250000, 0x05}, {500000, 0x06}};
  uint8_t best = 0x04; uint32_t bd = ~0u;
  for (auto& e : t) { uint32_t d = e.hz > hz ? e.hz - hz : hz - e.hz; if (d < bd) { bd = d; best = e.c; } }
  return best;
}
bool ldro(const Sx1262Config& c) { return (static_cast<double>(1u << c.sf) / c.bwHz) > 0.016; }
}  // namespace

bool Sx1262Radio::writev(uint8_t op, const std::vector<uint8_t>& params) {
  if (!bus_.waitNotBusy(50)) { fail("chip stuck busy"); return false; }
  std::vector<uint8_t> tx(1 + params.size()), rx(tx.size());
  tx[0] = op; std::copy(params.begin(), params.end(), tx.begin() + 1);
  if (!bus_.transfer(tx.data(), rx.data(), tx.size())) { fail("SPI transfer failed"); return false; }
  return true;
}
bool Sx1262Radio::write(uint8_t op, std::initializer_list<uint8_t> p) { return writev(op, std::vector<uint8_t>(p)); }

bool Sx1262Radio::read(uint8_t op, std::initializer_list<uint8_t> params, size_t lead, uint8_t* out, size_t olen) {
  if (!bus_.waitNotBusy(50)) { fail("chip stuck busy"); return false; }
  size_t n = 1 + params.size() + lead + olen;
  std::vector<uint8_t> tx(n, 0), rx(n, 0);
  tx[0] = op; std::copy(params.begin(), params.end(), tx.begin() + 1);
  if (!bus_.transfer(tx.data(), rx.data(), n)) { fail("SPI transfer failed"); return false; }
  std::copy(rx.begin() + 1 + params.size() + lead, rx.end(), out);
  return true;
}

bool Sx1262Radio::readSync(uint16_t& v) {
  uint8_t d[2];
  if (!read(OP_READ_REG, {static_cast<uint8_t>(REG_SYNC >> 8), static_cast<uint8_t>(REG_SYNC & 0xFF)}, 1, d, 2)) return false;
  v = static_cast<uint16_t>((d[0] << 8) | d[1]);
  return true;
}

std::string Sx1262Radio::diagnose() {
  uint8_t st = 0, irq[2] = {0, 0}, err[2] = {0, 0};
  if (!open_) return "radio closed";
  if (!read(OP_GET_STATUS, {}, 0, &st, 1) || !read(OP_GET_IRQ, {}, 1, irq, 2) || !read(OP_GET_DEV_ERR, {}, 1, err, 2)) return "SPI read failed";
  char b[160];
  std::snprintf(b, sizeof b, "status=%02X (mode %d, cmd-status %d)  irq=%02X%02X  device-errors=%02X%02X (bit0 RC64k, 1 RC13M, 2 PLL cal, 3 ADC cal, 4 img cal, 5 XOSC start, 6 PLL lock, 8 PA ramp)",
                st, (st >> 4) & 7, (st >> 1) & 7, irq[0], irq[1], err[0], err[1]);
  return b;
}

Probe Sx1262Radio::probe() {
  if (open_) return healthy() ? Probe::Present : Probe::Absent;
  if (!bus_.exists()) return Probe::Absent;
  bool wasOpen = bus_.isOpen();
  if (!wasOpen && !bus_.open()) return Probe::Absent;
  failed_ = false;
  bus_.reset();
  uint16_t v = 0;
  bool ok = readSync(v) && (v == 0x1424 || v == 0x3444);        // private / public LoRa sync word power-on values
  if (!wasOpen) bus_.close();
  failed_ = false;
  return ok ? Probe::Present : Probe::Absent;
}

float Sx1262Radio::airtimeSeconds(size_t len) const {
  double tsym = static_cast<double>(1u << cfg_.sf) / cfg_.bwHz;
  int de = ldro(cfg_) ? 1 : 0, cr = cfg_.crDenom - 4;
  double num = 8.0 * len - 4.0 * cfg_.sf + 28 + 16;
  double nsym = 8 + std::max(std::ceil(num / (4.0 * (cfg_.sf - 2 * de))) * (cr + 4), 0.0);
  return static_cast<float>((cfg_.preamble + 4.25 + nsym) * tsym);
}

bool Sx1262Radio::configure() {
  uint32_t frf = static_cast<uint32_t>((static_cast<uint64_t>(cfg_.freqHz) << 25) / 32000000ULL);
  uint8_t pw = static_cast<uint8_t>(std::max<int>(-9, std::min<int>(22, cfg_.txPowerDbm)));
  uint32_t dly = static_cast<uint32_t>(cfg_.tcxoDelayMs) * 64;                         // 15.625 us steps
  bool ok = write(OP_SET_STANDBY, {0x00}) &&
            write(OP_SET_REG_MODE, {static_cast<uint8_t>(cfg_.useLdo ? 0x00 : 0x01)}) &&
            (cfg_.tcxoCode < 0 || write(OP_SET_DIO3_TCXO, {static_cast<uint8_t>(cfg_.tcxoCode), static_cast<uint8_t>(dly >> 16), static_cast<uint8_t>(dly >> 8), static_cast<uint8_t>(dly)})) &&
            write(OP_CLR_DEV_ERR, {0x00, 0x00}) &&
            write(OP_CALIBRATE, {0x7F}) &&                                                    // must follow the TCXO setup
            write(OP_SET_PACKET_TYPE, {0x01}) &&
            write(OP_CALIBRATE_IMG, {0xE1, 0xE9}) &&                                          // 902-928 MHz image calibration
            write(OP_SET_RF_FREQ, {static_cast<uint8_t>(frf >> 24), static_cast<uint8_t>(frf >> 16), static_cast<uint8_t>(frf >> 8), static_cast<uint8_t>(frf)}) &&
            write(OP_SET_PA_CONFIG, {0x04, 0x07, 0x00, 0x01}) &&
            write(OP_WRITE_REG, {0x08, 0xE7, 0x38}) &&                                         // over-current limit 140 mA
            write(OP_SET_TX_PARAMS, {pw, 0x04}) &&
            write(OP_SET_BUF_BASE, {0x00, 0x00}) &&
            write(OP_SET_MOD_PARAMS, {cfg_.sf, bwCode(cfg_.bwHz), static_cast<uint8_t>(cfg_.crDenom - 4), static_cast<uint8_t>(ldro(cfg_) ? 1 : 0)}) &&
            write(OP_SET_PKT_PARAMS, {static_cast<uint8_t>(cfg_.preamble >> 8), static_cast<uint8_t>(cfg_.preamble & 0xFF), 0x00, 0xFF, 0x01, 0x00}) &&
            write(OP_WRITE_REG, {static_cast<uint8_t>(REG_SYNC >> 8), static_cast<uint8_t>(REG_SYNC & 0xFF), 0x14, 0x24}) &&        // private network sync word
            write(OP_SET_DIO_IRQ, {0x03, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});          // poll IRQ status; no pins needed
  if (ok && cfg_.dio2RfSwitch) ok = write(OP_DIO2_RFSW, {0x01});
  return ok;
}

bool Sx1262Radio::startRx() {
  txBusy_ = false;
  return write(OP_SET_PKT_PARAMS, {static_cast<uint8_t>(cfg_.preamble >> 8), static_cast<uint8_t>(cfg_.preamble & 0xFF), 0x00, 0xFF, 0x01, 0x00}) &&
         write(OP_SET_RX, {0xFF, 0xFF, 0xFF});                                                // continuous receive
}

bool Sx1262Radio::startTx(const std::vector<uint8_t>& f, uint32_t now) {
  std::vector<uint8_t> wb(1 + f.size()); wb[0] = 0x00; std::copy(f.begin(), f.end(), wb.begin() + 1);
  bool ok = write(OP_SET_STANDBY, {0x00}) &&
            write(OP_SET_PKT_PARAMS, {static_cast<uint8_t>(cfg_.preamble >> 8), static_cast<uint8_t>(cfg_.preamble & 0xFF), 0x00, static_cast<uint8_t>(f.size()), 0x01, 0x00}) &&
            writev(OP_WRITE_BUF, wb) &&
            write(OP_CLR_IRQ, {0xFF, 0xFF}) &&
            write(OP_SET_TX, {0x00, 0x00, 0x00});
  if (ok) { txBusy_ = true; txDeadlineMs_ = now + static_cast<uint32_t>(airtimeSeconds(f.size()) * 2000.f) + 1000; }
  return ok;
}

bool Sx1262Radio::open() {
  if (open_) return true;
  if (!bus_.exists() || !bus_.open()) return false;
  failed_ = false; err_.clear(); txq_.clear(); rx_.clear(); txBusy_ = false;
  bus_.reset();
  uint16_t v = 0;
  if (!readSync(v) || (v != 0x1424 && v != 0x3444)) { bus_.close(); return false; }
  if (!bus_.setRfSwitch(true)) { bus_.close(); return false; }
  if (!configure() || !startRx()) { bus_.setRfSwitch(false); bus_.close(); return false; }
  open_ = true; nextHealthMs_ = 0;
  return true;
}

void Sx1262Radio::close() {
  if (!open_) return;
  if (!failed_) write(OP_SET_STANDBY, {0x00});
  bus_.setRfSwitch(false);
  bus_.close();
  open_ = false; txq_.clear(); txBusy_ = false;
}

bool Sx1262Radio::send(const std::vector<uint8_t>& frame) {
  if (!open_ || failed_ || frame.empty() || frame.size() > 64) return false;
  if (txq_.size() >= cfg_.maxTxQueue) txq_.pop_front();
  txq_.push_back(frame);
  return true;
}

size_t Sx1262Radio::receive(std::vector<std::vector<uint8_t>>& out) {
  size_t n = rx_.size();
  for (auto& f : rx_) out.push_back(std::move(f));
  rx_.clear();
  return n;
}

void Sx1262Radio::service(uint32_t now) {
  if (!open_ || failed_) return;
  if (bus_.failed()) { fail("bus lost"); return; }
  uint8_t irq[2];
  if (!read(OP_GET_IRQ, {}, 1, irq, 2)) return;
  uint16_t flags = static_cast<uint16_t>((irq[0] << 8) | irq[1]);
  if (flags) write(OP_CLR_IRQ, {static_cast<uint8_t>(flags >> 8), static_cast<uint8_t>(flags & 0xFF)});

  if (flags & IRQ_RX_DONE) {
    if (flags & IRQ_CRC_ERR) crcErrors_++;
    else {
      uint8_t st[2];
      if (read(OP_GET_RX_BUF, {}, 1, st, 2) && st[0] > 0 && st[0] <= 64) {
        std::vector<uint8_t> f(st[0]);
        if (read(OP_READ_BUF, {st[1]}, 1, f.data(), f.size())) {
          Frame d;
          if (decodeFrame(f.data(), f.size(), d)) rx_.push_back(std::move(f));      // only well-formed game frames leave the radio
        }
      }
    }
  }
  if (flags & IRQ_TX_DONE) txDone_++;
  if (txBusy_ && ((flags & IRQ_TX_DONE) || (flags & IRQ_TIMEOUT) || now > txDeadlineMs_)) { if (!startRx()) return; }
  if (!txBusy_ && !txq_.empty()) {
    auto f = txq_.front(); txq_.pop_front();
    if (!startTx(f, now)) return;
  }
  if (now >= nextHealthMs_) {                                                              // chip still alive and in a sane mode?
    nextHealthMs_ = now + cfg_.healthEveryMs;
    uint8_t s = 0;
    if (!read(OP_GET_STATUS, {}, 0, &s, 1)) return;
    int mode = (s >> 4) & 7;
    if (s == 0x00 || s == 0xFF || mode < 2 || mode > 6) fail("chip not responding");
  }
}

}  // namespace cz
