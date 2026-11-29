// App settings file (key = value, '#' comments), e.g. ~/.config/civ-zero/civ-zero.conf
// Radio pin / chip keys in the same file are read by loadPinConfig (non-strict) in sx1262_linux.
#pragma once
#include <string>
#include "../radio/radio_manager.h"

namespace cz {

struct AppConfig {
  RadioMode mode = RadioMode::LoraPlusBle;
  bool sound = true;
  int volume = 2;
  uint32_t secondsPerTick = 60;                    // game speed: one turn per minute by default
  bool useLora = true, useBle = true;
  bool useGps = true;
  bool mirror = false;                             // stream the screen to a PC viewer (see tools/civ-mirror.py)
  int mirrorPort = 47890;
  std::string audioDevice = "plughw:CARD=ES8389Audio,DEV=0";
  std::string gpsDevice = "/dev/serial0";
  std::string dataDir;                             // empty = ~/.local/share/civ-zero
};

// Returns false and sets err on a bad value. Unknown keys are ignored (they may belong to the radio section).
bool parseAppConfig(const std::string& text, AppConfig& cfg, std::string& err);
bool loadAppConfig(const std::string& path, AppConfig& cfg, std::string& err);

}  // namespace cz
