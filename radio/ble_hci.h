// Bluetooth LE radio over raw HCI (Bluetooth Core spec Vol 4 Part E). Non-connectable advertising
// carries the data; passive scanning receives it. No BlueZ/D-Bus dependency.
//
// HARDWARE STATUS: the command/event encoding, the state machine and the chunking are tested against a
// simulated controller. HciSocketTransport (the Linux kernel socket) has NOT been run on real hardware.
#pragma once
#include <deque>
#include <string>
#include <vector>
#include "ble_frag.h"
#include "radio.h"

namespace cz {

// ---- HCI packet helpers (H4 framing: 0x01 command, 0x04 event) ----
namespace hci {
constexpr uint16_t OP_RESET = 0x0C03;
constexpr uint16_t OP_SET_EVENT_MASK = 0x0C01;
constexpr uint16_t OP_LE_SET_EVENT_MASK = 0x2001;
constexpr uint16_t OP_LE_SET_ADV_PARAMS = 0x2006;
constexpr uint16_t OP_LE_SET_ADV_DATA = 0x2008;
constexpr uint16_t OP_LE_SET_ADV_ENABLE = 0x200A;
constexpr uint16_t OP_LE_SET_SCAN_PARAMS = 0x200B;
constexpr uint16_t OP_LE_SET_SCAN_ENABLE = 0x200C;
constexpr uint16_t kCompanyId = 0xFFFF;   // "reserved for testing" company id; used only to tag our adverts

struct AdvReport { uint64_t addr = 0; uint8_t addrType = 0; std::vector<uint8_t> data; int8_t rssi = 0; };

std::vector<uint8_t> command(uint16_t opcode, const std::vector<uint8_t>& params);
std::vector<uint8_t> advDataFor(const std::vector<uint8_t>& payload);               // AD structure; empty if payload > 27 B
bool extractPayload(const std::vector<uint8_t>& adData, std::vector<uint8_t>& payload);   // our manufacturer AD, if present
bool parseAdvReports(const uint8_t* pkt, size_t n, std::vector<AdvReport>& out);   // LE Meta / Advertising Report event
}  // namespace hci

class IHciTransport {
 public:
  virtual ~IHciTransport() {}
  virtual bool present() = 0;                       // is a Bluetooth controller there?
  virtual bool open() = 0;
  virtual void close() = 0;
  virtual bool write(const uint8_t* d, size_t n) = 0;   // one H4 packet
  virtual int read(uint8_t* d, size_t cap) = 0;         // NON-blocking: one H4 packet, 0 = none, <0 = error
};

struct BleConfig {
  uint32_t dwellMs = 100;        // how long each chunk stays on air before the next one
  uint8_t cycles = 3;            // times the whole chunk set is repeated
  uint16_t advIntervalMin = 0x0020, advIntervalMax = 0x0030;   // 20-30 ms (units of 0.625 ms)
  uint16_t scanInterval = 0x0010, scanWindow = 0x0010;         // continuous scanning
  uint32_t cmdTimeoutMs = 1500;
  size_t maxTxQueue = 8;
};

class BleRadio : public IRadio {
 public:
  explicit BleRadio(IHciTransport& tr, BleConfig cfg = BleConfig()) : tr_(tr), cfg_(cfg) {}
  RadioKind kind() const override { return RadioKind::Ble; }
  Probe probe() override { return tr_.present() ? Probe::Present : Probe::Absent; }
  bool open() override;
  void close() override;
  bool isOpen() const override { return open_; }
  bool healthy() const override { return open_ && !failed_; }
  bool send(const std::vector<uint8_t>& frame) override;
  void service(uint32_t nowMs) override;
  size_t receive(std::vector<std::vector<uint8_t>>& out) override;
  bool ready() const { return ready_; }
  size_t advSeen() const { return advSeen_; }        // any advertising reports heard (proves scanning works)
  size_t ownChunks() const { return ownChunks_; }    // chunks carrying this game's tag
  const std::string& lastError() const { return err_; }

 private:
  struct Cmd { uint16_t op; std::vector<uint8_t> params; };
  void queueCmd(uint16_t op, std::vector<uint8_t> params) { cmds_.push_back({op, std::move(params)}); }
  bool pumpCmds(uint32_t now);
  bool readEvents(uint32_t now);
  void onEvent(const uint8_t* p, size_t n, uint32_t now);
  void advertise(uint32_t now);
  void fail(const std::string& why) { failed_ = true; err_ = why; }

  IHciTransport& tr_;
  BleConfig cfg_;
  BleReassembler reasm_;
  std::deque<Cmd> cmds_;
  std::deque<std::vector<uint8_t>> txq_;
  std::vector<std::vector<uint8_t>> rx_;
  std::string err_;
  size_t advSeen_ = 0, ownChunks_ = 0;
  bool open_ = false, failed_ = false, ready_ = false, inInit_ = false, awaiting_ = false, advOn_ = false, sending_ = false;
  uint16_t awaitOp_ = 0;
  uint32_t cmdSentMs_ = 0, nextSwitchMs_ = 0;
  std::vector<std::vector<uint8_t>> chunks_;
  size_t chunkIdx_ = 0;
  uint8_t cycle_ = 0, seq_ = 0;
};

// Linux kernel HCI socket (needs root / CAP_NET_ADMIN). Takes exclusive control of the adapter: it
// brings hciN down and binds the "user channel", so stop bluetoothd first (systemctl stop bluetooth).
class HciSocketTransport : public IHciTransport {
 public:
  explicit HciSocketTransport(int devId = 0) : dev_(devId) {}
  ~HciSocketTransport() override { close(); }
  bool present() override;
  bool open() override;
  void close() override;
  bool write(const uint8_t* d, size_t n) override;
  int read(uint8_t* d, size_t cap) override;
  const std::string& error() const { return err_; }

 private:
  int dev_, fd_ = -1;
  std::string err_;
};

}  // namespace cz
