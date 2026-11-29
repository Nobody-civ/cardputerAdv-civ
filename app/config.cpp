#include "config.h"
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace cz {

bool parseAppConfig(const std::string& text, AppConfig& c, std::string& err) {
  std::istringstream in(text);
  std::string line;
  int ln = 0;
  auto trim = [](std::string s) { size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r"); return a == std::string::npos ? std::string() : s.substr(a, b - a + 1); };
  while (std::getline(in, line)) {
    ln++;
    size_t h = line.find('#'); if (h != std::string::npos) line.erase(h);
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
    long n = std::strtol(v.c_str(), nullptr, 0);
    auto bad = [&](const char* why) { err = "line " + std::to_string(ln) + ": " + k + ": " + why; return false; };
    if (k == "policy") {
      if (v == "lora_plus_ble") c.mode = RadioMode::LoraPlusBle;
      else if (v == "lora_preferred") c.mode = RadioMode::LoraPreferred;
      else if (v == "ble_only") c.mode = RadioMode::BleOnly;
      else if (v == "lora_only") c.mode = RadioMode::LoraOnly;
      else return bad("expected lora_plus_ble | lora_preferred | ble_only | lora_only");
    } else if (k == "sound") c.sound = n != 0;
    else if (k == "volume") { if (n < 0 || n > 3) return bad("0..3"); c.volume = static_cast<int>(n); }
    else if (k == "seconds_per_tick") { if (n < 1 || n > 3600) return bad("1..3600"); c.secondsPerTick = static_cast<uint32_t>(n); }
    else if (k == "use_lora") c.useLora = n != 0;
    else if (k == "use_ble") c.useBle = n != 0;
    else if (k == "use_gps") c.useGps = n != 0;
    else if (k == "mirror") c.mirror = n != 0;
    else if (k == "mirror_port") { if (n < 1024 || n > 65535) return bad("1024..65535"); c.mirrorPort = static_cast<int>(n); }
    else if (k == "audio_device") c.audioDevice = v;
    else if (k == "gps_device") c.gpsDevice = v;
    else if (k == "data_dir") c.dataDir = v;
  }
  return true;
}

bool loadAppConfig(const std::string& path, AppConfig& c, std::string& err) {
  std::ifstream f(path);
  if (!f) return true;                              // no file = defaults
  std::stringstream ss; ss << f.rdbuf();
  return parseAppConfig(ss.str(), c, err);
}

}  // namespace cz
