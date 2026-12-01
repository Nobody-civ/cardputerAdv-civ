#include "ota_update.h"
#include <ArduinoJson.h>
#include <time.h>

namespace cz {

OtaUpdater::OtaUpdater() {}

void OtaUpdater::setConfig(const OtaConfig& config) {
  config_ = config;
}

String OtaUpdater::getCurrentVersion() const {
#ifdef FIRMWARE_VERSION
  return FIRMWARE_VERSION;
#else
  // Fall back to reading from LittleFS if not defined at compile time
  if (LittleFS.exists("/littlefs/version.txt")) {
    File f = LittleFS.open("/littlefs/version.txt", "r");
    String v = f.readString();
    f.close();
    v.trim();
    return v;
  }
  return "1.0.0";
#endif
}

String OtaUpdater::getLatestVersion() {
  // Query GitHub API for latest release
  if (!connectWifi()) return "";
  
  HTTPClient http;
  String url = "https://api.github.com/repos/" + config_.githubRepo + "/releases/latest";
  
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  http.setUserAgent("Cardputer-Civ-OTA/1.0");
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to fetch release info: HTTP " + String(code);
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
  http.setTimeout(60000);
  http.setUserAgent("Cardputer-Civ-OTA/1.0");
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to download firmware: HTTP " + String(code);
    http.end();
    return false;
  }
  
  size_t contentLength = http.getSize();
  if (contentLength == 0) {
    error_ = "Invalid firmware size";
    http.end();
    return false;
  }
  
  // Begin update - use size 0 for unknown size on ESP32-S3
  bool ok = Update.begin(0);
  if (!ok) {
    int errCode = Update.getError();
    error_ = "Update.begin failed: code=" + String(errCode) + ", msg=" + String(Update.errorString());
    http.end();
    return false;
  }
  
  setState(OtaState::Flashing);
  
  // Stream firmware to flash
  WiFiClient* stream = http.getStreamPtr();
  size_t written = Update.writeStream(*stream);
  
  if (written != contentLength) {
    int errCode = Update.getError();
    error_ = "Write failed: expected " + String(contentLength) + ", wrote " + String(written) + ", code=" + String(errCode);
    Update.end(false);
    http.end();
    return false;
  }
  
  http.end();
  
  // End update and reboot
  if (!Update.end(true)) {
    int errCode = Update.getError();
    error_ = "Update.end failed: code=" + String(errCode) + ", msg=" + String(Update.errorString());
    return false;
  }
  
  setState(OtaState::Rebooting);
  delay(1000);
  ESP.restart();
  
  return true;
}

// Compare two semantic versions. Returns true if a > b.
static bool versionGreater(const String& a, const String& b) {
  // Strip 'v' prefix if present
  String va = a, vb = b;
  if (va.startsWith("v")) va = va.substring(1);
  if (vb.startsWith("v")) vb = vb.substring(1);
  
  // Split by '.' and compare each component numerically
  int i = 0, j = 0;
  while (i < va.length() || j < vb.length()) {
    // Extract next numeric component from a
    long numA = 0;
    while (i < va.length() && isDigit(va[i])) {
      numA = numA * 10 + (va[i] - '0');
      i++;
    }
    if (i < va.length() && va[i] == '.') i++;  // skip dot
    
    // Extract next numeric component from b
    long numB = 0;
    while (j < vb.length() && isDigit(vb[j])) {
      numB = numB * 10 + (vb[j] - '0');
      j++;
    }
    if (j < vb.length() && vb[j] == '.') j++;  // skip dot
    
    if (numA > numB) return true;
    if (numA < numB) return false;
  }
  return false;  // equal
}

bool OtaUpdater::checkForUpdates(String& latestVersion) {
  String current = getCurrentVersion();
  String remote = getLatestVersion();
  
  if (remote == "") return false;
  
  latestVersion = remote;
  
  // Proper semantic version comparison
  return versionGreater(remote, current);
}

bool OtaUpdater::startUpdate() {
  setState(OtaState::Idle);
  error_.clear();
  progress_ = 0.0f;
  
  // Connect to WiFi
  if (!connectWifi()) return false;
  
  // Sync time via NTP (required for SSL certificate verification)
  configTzTime("UTC", "pool.ntp.org", "time.nist.gov");
  time_t now = time(nullptr);
  int ntpAttempts = 0;
  while (now < 1700000000 && ntpAttempts < 20) {  // Wait until after Nov 2023
    delay(500);
    now = time(nullptr);
    ntpAttempts++;
  }
  if (now < 1700000000) {
    error_ = "NTP sync failed - SSL verification may fail";
    // Continue anyway, but warn user
  }
  
  // Verify WiFi is still connected before making HTTP requests
  if (WiFi.status() != WL_CONNECTED) {
    error_ = "WiFi disconnected during update check";
    return false;
  }
  
  // Get latest release info from GitHub API
  String url = "https://api.github.com/repos/" + config_.githubRepo + "/releases/latest";
  
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  http.setUserAgent("Cardputer-Civ-OTA/1.0");
  http.begin(url);
  
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    error_ = "Failed to fetch release info: HTTP " + String(code);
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
  
  // Check if we actually need to update
  String currentVersion = getCurrentVersion();
  if (!versionGreater(tag, currentVersion)) {
    error_.clear();  // Not an error, just up to date
    return false;   // No update needed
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