// Minimal NMEA 0183 parser for the Cap's GPS (GGA + RMC). Checksums are verified; junk is ignored.
#pragma once
#include <cstdint>
#include <string>

namespace cz {

struct GpsFix {
  bool valid = false;
  double lat = 0, lon = 0;      // decimal degrees, N/E positive
  int sats = 0;
  uint32_t updatedMs = 0;
};

class NmeaParser {
 public:
  void feed(const uint8_t* d, size_t n, uint32_t nowMs) {
    for (size_t i = 0; i < n; i++) {
      char c = static_cast<char>(d[i]);
      if (c == '$') line_.clear();
      if (c == '\n' || c == '\r') { if (!line_.empty()) handle(line_, nowMs); line_.clear(); }
      else if (line_.size() < 120) line_.push_back(c);
      else line_.clear();
    }
  }
  const GpsFix& fix() const { return fix_; }
  bool handle(const std::string& s, uint32_t nowMs);
  static bool checksumOk(const std::string& s);

 private:
  std::string line_;
  GpsFix fix_;
};

}  // namespace cz
