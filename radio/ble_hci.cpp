#include "ble_hci.h"
#include "../core/protocol.h"
#include <cerrno>
#include <cstring>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cz {

// ================================================================ HCI helpers
namespace hci {

std::vector<uint8_t> command(uint16_t opcode, const std::vector<uint8_t>& params) {
  std::vector<uint8_t> p = {0x01, static_cast<uint8_t>(opcode & 0xFF), static_cast<uint8_t>(opcode >> 8), static_cast<uint8_t>(params.size())};
  p.insert(p.end(), params.begin(), params.end());
  return p;
}

bool parseAdvReports(const uint8_t* p, size_t n, std::vector<AdvReport>& out) {
  if (n < 5 || p[0] != 0x04 || p[1] != 0x3E || p[3] != 0x02) return false;
  size_t plen = p[2];
  if (3 + plen > n) return false;
  size_t end = 3 + plen, off = 5;
  size_t reports = p[4];
  for (size_t r = 0; r < reports; r++) {              // row layout, as the Linux kernel/BlueZ reads it (controllers send 1 report)
    if (off + 9 > end) return false;
    AdvReport a;
    a.addrType = p[off + 1];
    uint64_t addr = 0;
    for (int i = 5; i >= 0; i--) addr = (addr << 8) | p[off + 2 + i];
    a.addr = addr;
    size_t dl = p[off + 8];
    if (off + 9 + dl + 1 > end) return false;
    a.data.assign(p + off + 9, p + off + 9 + dl);
    a.rssi = static_cast<int8_t>(p[off + 9 + dl]);
    out.push_back(std::move(a));
    off += 9 + dl + 1;
  }
  return true;
}

}  // namespace hci

// ================================================================ BleRadio
bool BleRadio::open() {
  if (open_) return true;
  if (!tr_.open()) return false;
  open_ = true; failed_ = false; ready_ = false; awaiting_ = false; advOn_ = false; sending_ = false;
  err_.clear(); cmds_.clear(); txq_.clear(); rx_.clear(); reasm_.clear(); chunks_.clear();

  // 1) known state  2) allow LE Meta events (OFF by default in the spec)  3) advertising + scanning setup
  queueCmd(hci::OP_RESET, {});
  queueCmd(hci::OP_SET_EVENT_MASK, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0x00, 0x20});   // default mask | bit 61 (LE Meta)
  queueCmd(hci::OP_LE_SET_EVENT_MASK, {0x1F, 0, 0, 0, 0, 0, 0, 0});                     // advertising reports on
  queueCmd(hci::OP_LE_SET_ADV_PARAMS, {static_cast<uint8_t>(cfg_.advIntervalMin & 0xFF), static_cast<uint8_t>(cfg_.advIntervalMin >> 8),
                                       static_cast<uint8_t>(cfg_.advIntervalMax & 0xFF), static_cast<uint8_t>(cfg_.advIntervalMax >> 8),
                                       0x03,                       // ADV_NONCONN_IND
                                       0x00, 0x00,                 // own address: public; peer address type (unused)
                                       0, 0, 0, 0, 0, 0,           // peer address (unused)
                                       0x07,                       // all three advertising channels
                                       0x00});                     // no filter policy
  queueCmd(hci::OP_LE_SET_SCAN_PARAMS, {0x00,                                          // passive
                                        static_cast<uint8_t>(cfg_.scanInterval & 0xFF), static_cast<uint8_t>(cfg_.scanInterval >> 8),
                                        static_cast<uint8_t>(cfg_.scanWindow & 0xFF), static_cast<uint8_t>(cfg_.scanWindow >> 8),
                                        0x00, 0x00});                                  // own address public; accept all
  queueCmd(hci::OP_LE_SET_SCAN_ENABLE, {0x01, 0x00});                                  // enable; do NOT filter duplicates (each chunk repeats)
  inInit_ = true;
  return true;
}

void BleRadio::close() {
  if (!open_) return;
  if (!failed_) {
    auto a = hci::command(hci::OP_LE_SET_ADV_ENABLE, {0x00});
    auto s = hci::command(hci::OP_LE_SET_SCAN_ENABLE, {0x00, 0x00});
    tr_.write(a.data(), a.size());
    tr_.write(s.data(), s.size());
  }
  tr_.close();
  open_ = false; ready_ = false; inInit_ = false; awaiting_ = false; cmds_.clear(); txq_.clear(); chunks_.clear();
}

bool BleRadio::send(const std::vector<uint8_t>& frame) {
  if (!open_ || failed_ || frame.empty() || frame.size() > kBleChunkData * kBleMaxChunks) return false;
  if (txq_.size() >= cfg_.maxTxQueue) txq_.pop_front();
  txq_.push_back(frame);
  return true;
}

size_t BleRadio::receive(std::vector<std::vector<uint8_t>>& out) {
  size_t n = rx_.size();
  for (auto& f : rx_) out.push_back(std::move(f));
  rx_.clear();
  return n;
}

bool BleRadio::pumpCmds(uint32_t now) {
  if (awaiting_) {
    if (now - cmdSentMs_ > cfg_.cmdTimeoutMs) fail("controller did not answer a command");
    return false;
  }
  if (cmds_.empty()) return false;
  Cmd c = cmds_.front();
  cmds_.pop_front();
  std::vector<uint8_t> pkt = hci::command(c.op, c.params);
  if (!tr_.write(pkt.data(), pkt.size())) { fail("write to controller failed"); return false; }
  awaiting_ = true; awaitOp_ = c.op; cmdSentMs_ = now;
  return true;
}

void BleRadio::onEvent(const uint8_t* p, size_t n, uint32_t now) {
  if (n < 3 || p[0] != 0x04) return;
  if (p[1] == 0x0E && n >= 7) {                       // Command Complete
    uint16_t op = static_cast<uint16_t>(p[4] | (p[5] << 8));
    if (awaiting_ && op == awaitOp_) {
      awaiting_ = false;
      if (p[6] != 0) fail("controller rejected a command");
    }
  } else if (p[1] == 0x0F && n >= 7) {                // Command Status: only an error matters to us
    uint16_t op = static_cast<uint16_t>(p[5] | (p[6] << 8));
    if (awaiting_ && op == awaitOp_ && p[3] != 0) { awaiting_ = false; fail("controller rejected a command"); }
  } else if (p[1] == 0x3E) {
    std::vector<hci::AdvReport> reps;
    if (!hci::parseAdvReports(p, n, reps)) return;
    advSeen_ += reps.size();
    for (auto& r : reps) {
      std::vector<uint8_t> payload, frame;
      if (!hci::extractPayload(r.data, payload)) continue;
      if (!payload.empty() && payload[0] == kBleTag) ownChunks_++;
      if (reasm_.feed(r.addr, payload.data(), payload.size(), now, frame)) {
        Frame f;
        if (decodeFrame(frame.data(), frame.size(), f)) rx_.push_back(std::move(frame));   // only well-formed game frames leave the radio
      }
    }
  }
}

bool BleRadio::readEvents(uint32_t now) {
  bool any = false;
  uint8_t buf[300];
  for (int i = 0; i < 64; i++) {
    int n = tr_.read(buf, sizeof buf);
    if (n < 0) { fail("read from controller failed"); break; }
    if (n == 0) break;
    any = true;
    onEvent(buf, static_cast<size_t>(n), now);
  }
  return any;
}

void BleRadio::advertise(uint32_t now) {
  if (!ready_ || awaiting_ || !cmds_.empty()) return;
  if (!sending_) {
    if (txq_.empty()) return;
    chunks_ = bleSplit(txq_.front(), seq_++);
    txq_.pop_front();
    if (chunks_.empty()) return;
    chunkIdx_ = 0; cycle_ = 0; sending_ = true;
    queueCmd(hci::OP_LE_SET_ADV_DATA, [&] { auto ad = hci::advDataFor(chunks_[0]); std::vector<uint8_t> p; p.push_back(static_cast<uint8_t>(ad.size())); p.insert(p.end(), ad.begin(), ad.end()); p.resize(32, 0); return p; }());
    if (!advOn_) { queueCmd(hci::OP_LE_SET_ADV_ENABLE, {0x01}); advOn_ = true; }
    nextSwitchMs_ = now + cfg_.dwellMs;
    return;
  }
  if (now < nextSwitchMs_) return;
  if (++chunkIdx_ >= chunks_.size()) { chunkIdx_ = 0; cycle_++; }
  if (cycle_ >= cfg_.cycles) {
    queueCmd(hci::OP_LE_SET_ADV_ENABLE, {0x00});
    advOn_ = false; sending_ = false;
    return;
  }
  auto ad = hci::advDataFor(chunks_[chunkIdx_]);
  std::vector<uint8_t> p;
  p.push_back(static_cast<uint8_t>(ad.size()));
  p.insert(p.end(), ad.begin(), ad.end());
  p.resize(32, 0);
  queueCmd(hci::OP_LE_SET_ADV_DATA, p);
  nextSwitchMs_ = now + cfg_.dwellMs;
}

void BleRadio::service(uint32_t now) {
  if (!open_ || failed_) return;
  for (int iter = 0; iter < 16; iter++) {             // let command/response pairs complete within one tick
    bool a = readEvents(now);
    bool b = pumpCmds(now);
    if (failed_) return;
    if (inInit_ && cmds_.empty() && !awaiting_) { ready_ = true; inInit_ = false; }
    if (!a && !b) break;
  }
  advertise(now);
  for (int iter = 0; iter < 4 && !failed_; iter++) { bool a = readEvents(now); bool b = pumpCmds(now); if (!a && !b) break; }
}

// ================================================================ Linux raw HCI socket
namespace {
constexpr int kBtProtoHci = 1;
constexpr uint16_t kHciChannelUser = 1;
struct SockaddrHci { sa_family_t family; uint16_t dev; uint16_t channel; };
constexpr unsigned long kHciDevDown = 0x400448CA;     // _IOW('H', 202, int)
}  // namespace

bool HciSocketTransport::present() {
  struct stat st;
  std::string path = "/sys/class/bluetooth/hci" + std::to_string(dev_);
  return ::stat(path.c_str(), &st) == 0;
}

bool HciSocketTransport::open() {
  if (fd_ >= 0) return true;
  err_.clear();
  int fd = ::socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, kBtProtoHci);
  if (fd < 0) { err_ = std::string("socket: ") + std::strerror(errno) + (errno == EPERM || errno == EACCES ? " (run as root)" : ""); return false; }
  ::ioctl(fd, kHciDevDown, dev_);                      // user channel requires the interface to be down
  SockaddrHci addr = {AF_BLUETOOTH, static_cast<uint16_t>(dev_), kHciChannelUser};
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    int e = errno;
    err_ = std::string("bind hci") + std::to_string(dev_) + ": " + std::strerror(e);
    if (e == EBUSY || e == EALREADY) err_ += " (adapter in use: stop the bluetooth service)";
    else if (e == EPERM || e == EACCES) err_ += " (run as root)";
    else if (e == ENODEV) err_ += " (no such adapter)";
    ::close(fd);
    return false;
  }
  fd_ = fd;
  return true;
}

void HciSocketTransport::close() {
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}

bool HciSocketTransport::write(const uint8_t* d, size_t n) {
  if (fd_ < 0) return false;
  ssize_t w = ::write(fd_, d, n);
  return w == static_cast<ssize_t>(n);
}

int HciSocketTransport::read(uint8_t* d, size_t cap) {
  if (fd_ < 0) return -1;
  ssize_t r = ::read(fd_, d, cap);
  if (r >= 0) return static_cast<int>(r);
  if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return 0;
  return -1;
}

}  // namespace cz
