// Portable BLE advertisement helpers (no OS dependencies): shared by the Linux HCI radio and the ESP32 (NimBLE) radio,
// so both build and parse exactly the same manufacturer-specific AD structure.
#include "ble_hci.h"

namespace cz {
namespace hci {

std::vector<uint8_t> advDataFor(const std::vector<uint8_t>& payload) {
  if (payload.size() > 27) return {};
  std::vector<uint8_t> ad = {static_cast<uint8_t>(payload.size() + 3), 0xFF, static_cast<uint8_t>(kCompanyId & 0xFF), static_cast<uint8_t>(kCompanyId >> 8)};
  ad.insert(ad.end(), payload.begin(), payload.end());
  return ad;
}

bool extractPayload(const std::vector<uint8_t>& ad, std::vector<uint8_t>& payload) {
  size_t i = 0;
  while (i < ad.size()) {
    size_t len = ad[i];
    if (len == 0 || i + 1 + len > ad.size()) return false;
    if (ad[i + 1] == 0xFF && len >= 4 && (ad[i + 2] | (ad[i + 3] << 8)) == kCompanyId) {
      payload.assign(ad.begin() + i + 4, ad.begin() + i + 1 + len);
      return true;
    }
    i += 1 + len;
  }
  return false;
}

}  // namespace hci
}  // namespace cz
