#pragma once
#include <string>
#include <vector>
#include "bytes.h"

namespace cz {

#include <functional>

class Chat {
 public:
  std::function<void(uint8_t, uint32_t, const std::vector<uint8_t>&)> send;
  std::function<uint32_t()> selfId;
  std::function<std::string(uint32_t)> nameOf;

  void broadcast(const std::string& msg) {
    if (!msg.empty()) {
      msgHistory.push_back(msg);
      if (msgHistory.size() > 100) msgHistory.erase(msgHistory.begin());
    }
  }
  void clearMessages() { msgHistory.clear(); }
  const std::vector<std::string>& history() const { return msgHistory; }
  std::vector<std::string> blocked;
  
  // Serialization
  void write(ByteWriter& w) const {
    w.u8(static_cast<uint8_t>(blocked.size()));
    for (const auto& b : blocked) {
      w.u8(static_cast<uint8_t>(b.size()));
      if (!b.empty()) w.fixedStr(b, b.size());
    }
  }
  void read(ByteReader& r) {
    msgHistory.clear();
    blocked.clear();
    size_t n = r.u8();
    for (size_t i = 0; i < n && r.ok(); i++) {
      size_t len = r.u8();
      std::string b = len > 0 ? r.fixedStr(len) : "";
      blocked.push_back(b);
    }
  }
 private:
  std::vector<std::string> msgHistory;
};

}  // namespace cz