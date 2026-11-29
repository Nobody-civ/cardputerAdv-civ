#include "lora_radio.h"

namespace cz {

Probe LoraRadio::probe() {
  if (cfg_.detect == LoraDetect::Off) return Probe::Absent;
  return port_.exists() ? Probe::Present : Probe::Absent;
}

bool LoraRadio::open() {
  if (open_) return true;
  if (!port_.open()) return false;
  deframer_.reset();
  rx_.clear();
  open_ = true;
  return true;
}

void LoraRadio::close() {
  port_.close();
  open_ = false;
}

bool LoraRadio::send(const std::vector<uint8_t>& frame) {
  if (!open_ || frame.empty() || frame.size() > maxFrame()) return false;
  std::vector<uint8_t> link = linkEncode(frame);
  int w = port_.write(link.data(), link.size());
  return w == static_cast<int>(link.size());
}

void LoraRadio::service(uint32_t) {
  if (!open_) return;
  uint8_t buf[128];
  for (int i = 0; i < 16; i++) {                       // bounded work per tick
    int n = port_.read(buf, sizeof buf);
    if (n <= 0) break;
    deframer_.feed(buf, static_cast<size_t>(n), rx_);
  }
}

size_t LoraRadio::receive(std::vector<std::vector<uint8_t>>& out) {
  size_t n = rx_.size();
  for (auto& f : rx_) out.push_back(std::move(f));
  rx_.clear();
  return n;
}

}  // namespace cz
