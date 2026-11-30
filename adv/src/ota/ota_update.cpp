#include "ota_update.h"
#include <ArduinoJson.h>

namespace cz {

OtaUpdater::OtaUpdater() {}

void OtaUpdater::setConfig(const OtaConfig& config) {
  config_ = config;
}

String OtaUpdater::getCurrentVersion() const {
  // Read version from LittleFS or return default
  if (LittleFS.exists("/littlefs/version.txt")) {
    File f = LittleFS.open("/littlefs/version.txt", "r");
    String v = f.readString();
    f.close();
    v.trim();
    return v;
  }
  return "1.0.0";
}

String OtaUpdater::getLatestVersion() {
  // Query GitHub API for latest release
  if (!connectWifi()) return "";
  
  HTTPClient http;
  String url = "https://api.github.com/repos/" + config_.githubRepo + "/releases/latest";
  
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(10000);
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to fetch release info: " + String(code);
    http.end();
    return "";
  }
  
  String body = http.getString();
  http.end();
  
  // Parse JSON response
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    error_ = "Failed to parse release info";
    return "";
  }
  
  String tag = doc["tag_name"].as<String>();
  return tag;
}

bool OtaUpdater::connectWifi() {
  setState(OtaState::ConnectingWifi);
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(config_.ssid.c_str(), config_.password.c_str());
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    attempts++;
  }
  
  if (WiFi.status() != WL_CONNECTED) {
    error_ = "Failed to connect to WiFi: " + config_.ssid;
    return false;
  }
  
  return true;
}

bool OtaUpdater::downloadAndFlash(const String& url) {
  setState(OtaState::Downloading);
  
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(30000);
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to download firmware: " + String(code);
    http.end();
    return false;
  }
  
  size_t contentLength = http.getSize();
  if (contentLength == 0 || contentLength > ESP.getFreeHeap()) {
    error_ = "Invalid firmware size";
    http.end();
    return false;
  }
  
  // Begin update
  bool ok = Update.begin(contentLength);
  if (!ok) {
    error_ = "Update.begin failed: " + String(Update.errorString());
    http.end();
    return false;
  }
  
  setState(OtaState::Flashing);
  
  // Stream firmware to flash
  WiFiClient* stream = http.getStreamPtr();
  size_t written = Update.writeStream(*stream);
  
  if (written != contentLength) {
    error_ = "Write failed: expected " + String(contentLength) + ", wrote " + String(written);
    Update.end();
    http.end();
    return false;
  }
  
  http.end();
  
  // End update and reboot
  if (!Update.end(true)) {
    error_ = "Update.end failed: " + String(Update.errorString());
    return false;
  }
  
  setState(OtaState::Rebooting);
  delay(1000);
  ESP.restart();
  
  return true;
}

bool OtaUpdater::checkForUpdates(String& latestVersion) {
  String current = getCurrentVersion();
  String remote = getLatestVersion();
  
  if (remote == "") return false;
  
  latestVersion = remote;
  
  // Simple version comparison (assumes semantic versioning)
  // For now, just check if they're different
  return current != remote;
}

bool OtaUpdater::startUpdate() {
  setState(OtaState::Idle);
  error_.clear();
  progress_ = 0.0f;
  
  // Connect to WiFi
  if (!connectWifi()) return false;
  
  // Get latest release info from GitHub API
  String url = "https://api.github.com/repos/" + config_.githubRepo + "/releases/latest";
  
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(10000);
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to fetch release info: " + String(code);
    http.end();
    return false;
  }
  
  String body = http.getString();
  http.end();
  
  // Parse JSON response to get download URL
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    error_ = "Failed to parse release info";
    return false;
  }
  
  String tag = doc["tag_name"].as<String>();
  if (tag == "") {
    error_ = "No tag found in release info";
    return false;
  }
  
  // Find the firmware asset download URL
  JsonArray assets = doc["assets"];
  String downloadUrl = "";
  for (JsonObject asset : assets) {
    String name = asset["name"].as<String>();
    if (name == "firmware.bin") {
      downloadUrl = asset["browser_download_url"].as<String>();
      break;
    }
  }
  
  if (downloadUrl == "") {
    error_ = "No firmware.bin found in release assets";
    return false;
  }
  
  // Download and flash
  return downloadAndFlash(downloadUrl);
}

}  // namespace cz