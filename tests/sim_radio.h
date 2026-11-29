// Simulated radios for tests: LoRa UART modules (with noise), a BLE HCI controller (that enforces HCI
// rules) and a configurable fake radio for manager policy tests.
#pragma once
#include <deque>
#include <set>
#include <utility>
#include <vector>
#include "../core/rng.h"
#include "../radio/ble_hci.h"
#include "../radio/lora_radio.h"
#include "../radio/radio.h"
#include "../radio/sx1262.h"

namespace sim {
using namespace cz;

// ------------------------------------------------------------------ LoRa UART modules
class SimSerial;
struct SerialAir {
  std::vector<SimSerial*> nodes;
  std::set<std::pair<int, int>> blocked;      // pairs out of range
  Rng rng{5};
  float corrupt = 0.f;                        // per-byte bit-flip probability
  bool garbage = false;                       // prepend random noise bytes to some deliveries
  bool inRange(int a, int b) const { return !blocked.count({a, b}) && !blocked.count({b, a}); }
  void transmit(int from, const uint8_t* d, size_t n);
};

class SimSerial : public ISerialPort {
 public:
  SimSerial(SerialAir& air, int id_) : id(id_), air_(air) { air.nodes.push_back(this); }
  int id;
  bool nodeExists = true, opened = false, failedFlag = false, attached = true;
  size_t maxRead = 9;                          // UART reads return small, arbitrary-sized pieces
  std::deque<uint8_t> rx;
  bool exists() override { return nodeExists; }
  bool open() override { if (!nodeExists) return false; opened = true; failedFlag = false; rx.clear(); return true; }
  void close() override { opened = false; }
  bool isOpen() const override { return opened; }
  bool failed() const override { return failedFlag; }
  int write(const uint8_t* d, size_t n) override {
    if (!opened || failedFlag) return -1;
    if (attached) air_.transmit(id, d, n);
    return static_cast<int>(n);
  }
  int read(uint8_t* d, size_t cap) override {
    if (!opened || failedFlag) return -1;
    size_t n = 0;
    while (n < cap && n < maxRead && !rx.empty()) { d[n++] = rx.front(); rx.pop_front(); }
    return static_cast<int>(n);
  }
 private:
  SerialAir& air_;
};

inline void SerialAir::transmit(int from, const uint8_t* d, size_t n) {
  for (SimSerial* j : nodes) {
    if (j->id == from || !j->opened || !j->attached || !inRange(from, j->id)) continue;
    if (garbage && rng.chance(0.3f)) { int g = rng.irange(1, 6); for (int i = 0; i < g; i++) j->rx.push_back(static_cast<uint8_t>(rng.next())); }
    for (size_t i = 0; i < n; i++) {
      uint8_t b = d[i];
      if (corrupt > 0 && rng.chance(corrupt)) b ^= static_cast<uint8_t>(1u << rng.irange(0, 7));
      j->rx.push_back(b);
    }
  }
}

// ------------------------------------------------------------------ BLE controller
class SimBleAir;
class SimHci : public IHciTransport {
 public:
  SimHci(SimBleAir& air, uint64_t addr);
  uint64_t addr;
  bool presentFlag = true, opened = false;
  bool leMeta = false, advOn = false, scanOn = false, sawReset = false;
  std::vector<uint8_t> adv;
  int violations = 0;                          // HCI rules the host broke
  int cmdCount = 0;
  uint16_t rejectOp = 0;                       // if set, this opcode fails with status 0x0C
  bool mute = false;                           // controller stops answering commands
  std::deque<std::vector<uint8_t>> events;
  bool pendingEvt = false;

  bool present() override { return presentFlag; }
  bool open() override { if (!presentFlag) return false; opened = true; events.clear(); pendingEvt = false; return true; }
  void close() override { opened = false; advOn = scanOn = false; }
  bool write(const uint8_t* d, size_t n) override {
    if (!opened) return false;
    if (n < 4 || d[0] != 0x01 || n != 4u + d[3]) { violations++; return true; }
    uint16_t op = static_cast<uint16_t>(d[1] | (d[2] << 8));
    const uint8_t* p = d + 4;
    size_t pl = d[3];
    cmdCount++;
    if (pendingEvt) violations++;                                // host must wait for the previous command to complete
    if (op != 0x0C03 && !sawReset) violations++;                 // Reset comes first
    uint8_t status = 0;
    if (op == 0x0C03) { sawReset = true; leMeta = advOn = scanOn = false; adv.clear(); }
    else if (op == 0x0C01 && pl == 8) { uint64_t m = 0; for (int i = 7; i >= 0; i--) m = (m << 8) | p[i]; leMeta = (m >> 61) & 1; }
    else if (op == 0x2008) { if (pl != 32 || p[0] > 31) status = 0x12; else adv.assign(p + 1, p + 1 + p[0]); }
    else if (op == 0x200A && pl == 1) advOn = p[0];
    else if (op == 0x200C && pl == 2) scanOn = p[0];
    else if (op == 0x2006 && pl != 15) violations++;
    else if (op == 0x200B && pl != 7) violations++;
    if (rejectOp && op == rejectOp) status = 0x0C;
    if (mute) return true;
    events.push_back({0x04, 0x0E, 0x04, 0x01, static_cast<uint8_t>(op & 0xFF), static_cast<uint8_t>(op >> 8), status});
    pendingEvt = true;
    return true;
  }
  int read(uint8_t* d, size_t cap) override {
    if (!opened) return -1;
    if (events.empty()) return 0;
    std::vector<uint8_t> e = events.front();
    events.pop_front();
    if (e.size() > 1 && e[1] == 0x0E) pendingEvt = false;
    size_t n = e.size() < cap ? e.size() : cap;
    for (size_t i = 0; i < n; i++) d[i] = e[i];
    return static_cast<int>(n);
  }
 private:
};

class SimBleAir {
 public:
  std::vector<SimHci*> ctl;
  std::set<std::pair<int, int>> blocked;
  float drop = 0.3f;                           // chance a scanner misses an advertisement
  Rng rng{9};
  void tick() {                                // one 10 ms slot
    for (size_t s = 0; s < ctl.size(); s++) {
      SimHci* src = ctl[s];
      if (!src->opened || !src->advOn || src->adv.empty() || !rng.chance(0.4f)) continue;   // ~25 ms advertising interval
      for (size_t d = 0; d < ctl.size(); d++) {
        SimHci* dst = ctl[d];
        if (d == s || blocked.count({static_cast<int>(s), static_cast<int>(d)}) || blocked.count({static_cast<int>(d), static_cast<int>(s)})) continue;
        if (!dst->opened || !dst->scanOn || !dst->leMeta || rng.chance(drop)) continue;
        std::vector<uint8_t> e = {0x04, 0x3E, static_cast<uint8_t>(12 + src->adv.size()), 0x02, 0x01, 0x03, 0x00};
        for (int i = 0; i < 6; i++) e.push_back(static_cast<uint8_t>(src->addr >> (8 * i)));
        e.push_back(static_cast<uint8_t>(src->adv.size()));
        e.insert(e.end(), src->adv.begin(), src->adv.end());
        e.push_back(0xC0);
        dst->events.push_back(e);
      }
    }
  }
};

inline SimHci::SimHci(SimBleAir& air, uint64_t a) : addr(a) { air.ctl.push_back(this); }


// ------------------------------------------------------------------ SX1262 chip simulator
class SimSx1262;
struct Sx1262Air {
  std::vector<SimSx1262*> chips;
  std::set<std::pair<int, int>> blocked;
  Rng rng{11};
  uint32_t nowMs = 0;
  float drop = 0.f, crcFail = 0.f;
  void deliver(SimSx1262* from, const std::vector<uint8_t>& payload);
};

class SimSx1262 : public ISx1262Bus {
 public:
  SimSx1262(Sx1262Air& air, int id_) : id(id_), air_(air) { air.chips.push_back(this); }
  int id;
  bool nodeExists = true, opened = false, failedFlag = false, chipPresent = true, rfOn = false, dead = false;
  int violations = 0;                       // protocol rules the host broke
  // chip state
  uint8_t mode = 2;                         // 2=STBY_RC 5=RX 6=TX
  uint8_t packetType = 0xFF, sf = 0, bw = 0, cr = 0, pktLen = 0xFF;
  uint32_t frf = 0;
  uint16_t sync = 0x1424, irq = 0;
  bool configured = false;
  std::vector<uint8_t> buf = std::vector<uint8_t>(256, 0);
  uint8_t rxLen = 0, rxStart = 0, txLen = 0;
  uint32_t txEndMs = 0;
  std::vector<uint8_t> txPayload;
  int txCount = 0, tcxoCode = -1, regMode = -1;
  uint16_t devErr = 0;

  bool exists() override { return nodeExists; }
  bool open() override { if (!nodeExists) return false; opened = true; failedFlag = false; return true; }
  void close() override { opened = false; }
  bool isOpen() const override { return opened; }
  bool failed() const override { return failedFlag; }
  bool waitNotBusy(uint32_t) override { return !dead; }
  bool setRfSwitch(bool on) override { rfOn = on; return true; }
  void reset() override { mode = 2; sync = 0x1424; irq = 0; configured = false; packetType = 0xFF; }

  void update() {                           // lazy time: finish a transmission whose airtime elapsed
    if (mode == 6 && air_.nowMs >= txEndMs) { mode = 2; irq |= 0x0001; air_.deliver(this, txPayload); }
  }
  static bool rxParamsMatch(const SimSx1262& a, const SimSx1262& b) { return a.frf == b.frf && a.sf == b.sf && a.bw == b.bw && a.sync == b.sync && a.packetType == 1 && b.packetType == 1; }
  float airMs() const { double ts = static_cast<double>(1u << sf) / 125000.0; return static_cast<float>((12.25 + 8 + 8.0 * ((txLen + 4) / 4 + 1)) * ts * 1000.0); }

  bool transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
    if (!opened || failedFlag) return false;
    for (size_t i = 0; i < n; i++) rx[i] = 0;
    if (!chipPresent || n == 0) return true;
    update();
    uint8_t status = static_cast<uint8_t>(mode << 4);
    if (n > 1) rx[1] = status;                                     // the chip returns its status byte right after the opcode
    uint8_t op = tx[0];
    const uint8_t* p = tx + 1;
    size_t pl = n - 1;
    if (!configured && op != 0x1D && op != 0x80 && op != 0xC0) violations++;
    switch (op) {
      case 0x80: mode = 2; configured = true; break;
      case 0x8A: packetType = p[0]; break;
      case 0x86: frf = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; break;
      case 0x8B: sf = p[0]; bw = p[1]; cr = p[2]; break;
      case 0x8C: pktLen = p[3]; break;
      case 0x0D: if (pl >= 4 && p[0] == 0x07 && p[1] == 0x40) sync = static_cast<uint16_t>((p[2] << 8) | p[3]); break;
      case 0x1D: if (pl >= 4 && p[0] == 0x07 && p[1] == 0x40) { rx[4] = sync >> 8; rx[5] = sync & 0xFF; } break;
      case 0x0E: for (size_t i = 1; i < pl; i++) buf[(p[0] + i - 1) & 0xFF] = p[i]; txLen = static_cast<uint8_t>(pl - 1); if (txLen != pktLen) violations++; break;
      case 0x1E: for (size_t i = 0; i + 2 < pl; i++) rx[3 + i] = buf[(p[0] + i) & 0xFF]; break;
      case 0x12: rx[2] = irq >> 8; rx[3] = irq & 0xFF; break;
      case 0x02: irq &= static_cast<uint16_t>(~((p[0] << 8) | p[1])); break;
      case 0x13: rx[2] = rxLen; rx[3] = rxStart; break;
      case 0x82: mode = 5; break;
      case 0x83: {
        if (mode == 6) { violations++; break; }
        if (!rfOn) violations++;                                   // transmitting with the antenna switch off
        mode = 6; txEndMs = air_.nowMs + static_cast<uint32_t>(airMs()) + 1;
        txPayload.assign(buf.begin(), buf.begin() + txLen);
        txCount++;
        break;
      }
      case 0xC0: break;
      case 0x97: tcxoCode = p[0]; break;
      case 0x96: regMode = p[0]; break;
      case 0x17: rx[2] = devErr >> 8; rx[3] = devErr & 0xFF; break;
      default: break;                                             // other config commands accepted
    }
    return true;
  }
 private:
  Sx1262Air& air_;
};

inline void Sx1262Air::deliver(SimSx1262* from, const std::vector<uint8_t>& payload) {
  for (SimSx1262* d : chips) {
    if (d == from || !d->opened || !d->chipPresent || d->mode != 5 || blocked.count({from->id, d->id}) || blocked.count({d->id, from->id})) continue;
    if (!SimSx1262::rxParamsMatch(*from, *d) || rng.chance(drop)) continue;
    for (size_t i = 0; i < payload.size(); i++) d->buf[i] = payload[i];
    d->rxLen = static_cast<uint8_t>(payload.size()); d->rxStart = 0;
    d->irq |= 0x0002;
    if (rng.chance(crcFail)) d->irq |= 0x0040;
  }
}

// ------------------------------------------------------------------ configurable fake radio (manager tests)
class FakeRadio : public IRadio {
 public:
  explicit FakeRadio(RadioKind k) : k_(k) {}
  bool present = true, openOk = true, healthyFlag = true;
  bool open_ = false;
  int opens = 0, closes = 0;
  float air = 0.1f;
  size_t maxF = 64;
  std::vector<std::vector<uint8_t>> sent;
  std::vector<std::vector<uint8_t>> inbox;
  RadioKind kind() const override { return k_; }
  Probe probe() override { return present ? Probe::Present : Probe::Absent; }
  bool open() override { if (!openOk) return false; open_ = true; opens++; return true; }
  void close() override { if (open_) closes++; open_ = false; }
  bool isOpen() const override { return open_; }
  bool healthy() const override { return healthyFlag; }
  size_t maxFrame() const override { return maxF; }
  bool send(const std::vector<uint8_t>& f) override { sent.push_back(f); return true; }
  void service(uint32_t) override {}
  size_t receive(std::vector<std::vector<uint8_t>>& out) override { size_t n = inbox.size(); for (auto& f : inbox) out.push_back(f); inbox.clear(); return n; }
  float airtimeSeconds(size_t) const override { return air; }
 private:
  RadioKind k_;
};

}  // namespace sim
