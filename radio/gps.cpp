#include "gps.h"
#include <cstdlib>
#include <vector>

namespace cz {

bool NmeaParser::checksumOk(const std::string& s) {
  if (s.size() < 6 || s[0] != '$') return false;
  size_t star = s.rfind('*');
  if (star == std::string::npos || star + 3 != s.size()) return false;
  uint8_t x = 0;
  for (size_t i = 1; i < star; i++) x ^= static_cast<uint8_t>(s[i]);
  const std::string hex = s.substr(star + 1, 2);
  char* end = nullptr;
  long v = std::strtol(hex.c_str(), &end, 16);
  return end && *end == 0 && v == x;
}

static double coord(const std::string& v, const std::string& hemi, bool lon) {
  size_t dd = lon ? 3 : 2;
  if (v.size() < dd + 2) return 0;
  double deg = std::atof(v.substr(0, dd).c_str()), min = std::atof(v.c_str() + dd);
  double r = deg + min / 60.0;
  return (hemi == "S" || hemi == "W") ? -r : r;
}

bool NmeaParser::handle(const std::string& s, uint32_t nowMs) {
  if (!checksumOk(s)) return false;
  std::vector<std::string> f;
  std::string cur;
  for (size_t i = 1; i < s.size() - 3; i++) { if (s[i] == ',') { f.push_back(cur); cur.clear(); } else cur.push_back(s[i]); }
  f.push_back(cur);
  if (f.empty() || f[0].size() < 5) return false;
  std::string type = f[0].substr(f[0].size() - 3);              // GPGGA, GNGGA, BDGGA ... -> GGA
  if (type == "GGA" && f.size() >= 8) {
    int q = std::atoi(f[6].c_str());
    fix_.sats = std::atoi(f[7].c_str());
    fix_.valid = q > 0;
    if (fix_.valid) { fix_.lat = coord(f[2], f[3], false); fix_.lon = coord(f[4], f[5], true); fix_.updatedMs = nowMs; }
    return true;
  }
  if (type == "RMC" && f.size() >= 7) {
    bool a = f[2] == "A";
    if (!a) fix_.valid = false;
    else { fix_.valid = true; fix_.lat = coord(f[3], f[4], false); fix_.lon = coord(f[5], f[6], true); fix_.updatedMs = nowMs; }
    return true;
  }
  return false;
}

}  // namespace cz
