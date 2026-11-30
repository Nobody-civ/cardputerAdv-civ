// OTA update module for Cardputer-Adv Civilization game.
// Downloads firmware from GitHub releases and flashes it while preserving LittleFS save data.
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Update.h>
#include <LittleFS.h>

namespace cz {

enum class OtaState : uint8_t {
  Idle,
  ConnectingWifi,
  CheckingVersion,
  Downloading,
  Flashing,
  Rebooting,
  Error
};

struct OtaConfig {
  String ssid;
  String password;
  String githubRepo = "Nobody-civ/cardputerAdv-civ";
  String firmwareUrl = "";  // Will be constructed from repo + latest release
};

class OtaUpdater {
 public:
  OtaUpdater();
  
  void setConfig(const OtaConfig& config);
  OtaState getState() const { return state_; }
  String getError() const { return error_; }
  float getProgress() const { return progress_; }
  String getCurrentVersion() const;
  String getLatestVersion();
  
  // Start OTA update process (blocking)
  bool startUpdate();
  
  // Check for updates without installing
  bool checkForUpdates(String& latestVersion);
  
 private:
  OtaConfig config_;
  OtaState state_ = OtaState::Idle;
  String error_;
  float progress_ = 0.0f;
  
  bool connectWifi();
  bool downloadAndFlash(const String& url);
  void setState(OtaState s) { state_ = s; }
};

}  // namespace cz