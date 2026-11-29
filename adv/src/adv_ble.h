// Bluetooth LE radio for the ESP32-S3 (NimBLE). Speaks the same on-air format as the CardputerZero's raw-HCI radio:
// non-connectable advertisements carrying 24-byte chunks (manufacturer data, company 0xFFFF, tag 0xC7, see ble_frag.h).
#pragma once
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <deque>
#include <mutex>
#include "../../radio/ble_frag.h"
#include "../../radio/ble_hci.h"     // hci::advDataFor / extractPayload
#include "../../radio/radio.h"
#include "../../core/protocol.h"

namespace cz {

class NimBleRadio : public IRadio, public NimBLEAdvertisedDeviceCallbacks {
 public:
  RadioKind kind() const override { return RadioKind::Ble; }
  Probe probe() override { return Probe::Present; }        // built in
  bool open() override {
    if (open_) return true;
    NimBLEDevice::init("");
    if (!NimBLEDevice::getInitialized()) { err_ = "NimBLE init failed"; return false; }
    NimBLEDevice::setPower(ESP_PWR_LVL_P3);
    adv_ = NimBLEDevice::getAdvertising();
    adv_->setAdvertisementType(BLE_GAP_CONN_MODE_NON);      // non-connectable
    adv_->setMinInterval(0x20); adv_->setMaxInterval(0x30);
    scan_ = NimBLEDevice::getScan();
    scan_->setAdvertisedDeviceCallbacks(this, true);        // wantDuplicates: chunks repeat on purpose
    scan_->setActiveScan(false);
    scan_->setInterval(16); scan_->setWindow(16);           // continuous (0.625 ms units)
    scan_->setMaxResults(0);                                // do not keep results in RAM
    if (!scan_->start(0, nullptr, false)) { err_ = "BLE scan did not start"; return false; }
    open_ = true; failed_ = false; err_.clear();
    return true;
  }
  void close() override {
    if (!open_) return;
    if (scan_) scan_->stop();
    if (adv_) adv_->stop();
    NimBLEDevice::deinit(true);
    open_ = false; sending_ = false; txq_.clear();
  }
  bool isOpen() const override { return open_; }
  bool healthy() const override { return open_ && !failed_; }
  bool send(const std::vector<uint8_t>& frame) override {
    if (!open_ || frame.empty() || frame.size() > 64) return false;
    if (txq_.size() >= 8) txq_.pop_front();
    txq_.push_back(frame);
    return true;
  }
  void service(uint32_t now) override {
    if (!open_) return;
    if (!sending_) {
      if (txq_.empty()) return;
      chunks_ = bleSplit(txq_.front(), seq_++);
      txq_.pop_front();
      if (chunks_.empty()) return;
      chunkIdx_ = 0; cycle_ = 0; sending_ = true;
      setChunk(chunks_[0]);
      adv_->start();
      nextSwitchMs_ = now + 100;
      return;
    }
    if (static_cast<int32_t>(now - nextSwitchMs_) < 0) return;
    if (++chunkIdx_ >= chunks_.size()) { chunkIdx_ = 0; cycle_++; }
    if (cycle_ >= 3) { adv_->stop(); sending_ = false; return; }
    setChunk(chunks_[chunkIdx_]);
    nextSwitchMs_ = now + 100;
  }
  size_t receive(std::vector<std::vector<uint8_t>>& out) override {
    std::lock_guard<std::mutex> g(mu_);
    size_t n = rx_.size();
    for (auto& f : rx_) out.push_back(std::move(f));
    rx_.clear();
    return n;
  }
  const std::string& lastError() const { return err_; }
  uint32_t advSeen() const { return advSeen_; }

  // NimBLE host task: keep it short, hand the data to the main loop.
  void onResult(NimBLEAdvertisedDevice* d) override {
    advSeen_++;
    const uint8_t* p = d->getPayload();
    size_t n = d->getPayloadLength();
    std::vector<uint8_t> ad(p, p + n), chunk;
    if (!hci::extractPayload(ad, chunk) || chunk.empty() || chunk[0] != kBleTag) return;
    const uint8_t* a = d->getAddress().getNative();
    uint64_t addr = 0;
    for (int i = 5; i >= 0; i--) addr = (addr << 8) | a[i];
    std::vector<uint8_t> frame;
    std::lock_guard<std::mutex> g(mu_);
    if (!reasm_.feed(addr, chunk.data(), chunk.size(), millis(), frame)) return;
    if (!validFrame(frame)) return;
    if (rx_.size() < 32) rx_.push_back(std::move(frame));
  }

 private:
  static bool validFrame(const std::vector<uint8_t>& f) { Frame fr; return decodeFrame(f.data(), f.size(), fr); }   // same filter as the Linux BleRadio
  void setChunk(const std::vector<uint8_t>& chunk) {
    NimBLEAdvertisementData d;
    auto ad = hci::advDataFor(chunk);
    d.addData(std::string(reinterpret_cast<const char*>(ad.data()), ad.size()));
    adv_->setAdvertisementData(d);
  }

  NimBLEAdvertising* adv_ = nullptr;
  NimBLEScan* scan_ = nullptr;
  bool open_ = false, failed_ = false, sending_ = false;
  std::string err_;
  std::deque<std::vector<uint8_t>> txq_;
  std::vector<std::vector<uint8_t>> chunks_, rx_;
  size_t chunkIdx_ = 0; uint8_t cycle_ = 0, seq_ = 0;
  uint32_t nextSwitchMs_ = 0;
  volatile uint32_t advSeen_ = 0;
  BleReassembler reasm_;
  std::mutex mu_;
};

}  // namespace cz
