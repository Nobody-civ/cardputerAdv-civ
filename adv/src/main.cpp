// Civilization for the M5Stack Cardputer-Adv (ESP32-S3).
// Same game core, UI, radio manager and SX1262 driver as the CardputerZero build; only the glue differs:
//   screen  -> M5GFX (240x135)      keys -> Cardputer keyboard      sound -> M5 speaker
//   LoRa    -> Cap LoRa-1262 via AdvSx1262Bus      Bluetooth -> NimBLE      saves -> LittleFS
#include <Arduino.h>
#include <LittleFS.h>
#include <M5Cardputer.h>
#include <time.h>
#include <memory>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "../../app/tones.h"
#include "../../app/ui.h"
#include "../../radio/gps.h"
#include "../../radio/radio_manager.h"
#include "../../radio/sx1262.h"
#include "adv_ble.h"
#include "adv_bus.h"
#include "ota/ota_update.h"

using namespace cz;

namespace {
constexpr int kScreenW = 240, kScreenH = 135;
constexpr uint32_t kSecondsPerTick = 60;                 // same game speed as the Zero
constexpr const char* kSavePath = "/littlefs/save.bin";
constexpr const char* kClockPath = "/littlefs/lastrun";
constexpr const char* kUpdatePath = "/littlefs/update.czpack";
constexpr int kGpsRx = 15, kGpsTx = 13;                  // Cap LoRa-1262 GPS UART (M5Stack's page lists G15/G13; if no data, swap these two)

struct AlertQueue : IAlertSink {
  std::vector<Event> q;
  void notify(const Event& e) override { q.push_back(e); }
};

// ---- wall clock: the Adv's RTC if it has a sane time, otherwise "last known time + uptime" (no offline catch-up then).
uint32_t g_clockBase = 0, g_clockBaseMs = 0;
uint32_t wallSeconds() {
  if (M5.Rtc.isEnabled()) {
    auto dt = M5.Rtc.getDateTime();
    if (dt.date.year >= 2024) {
      struct tm t = {};
      t.tm_year = dt.date.year - 1900; t.tm_mon = dt.date.month - 1; t.tm_mday = dt.date.date;
      t.tm_hour = dt.time.hours; t.tm_min = dt.time.minutes; t.tm_sec = dt.time.seconds;
      return static_cast<uint32_t>(mktime(&t));
    }
  }
  return g_clockBase + (millis() - g_clockBaseMs) / 1000;
}
uint32_t readU32(const char* path) {
  FILE* f = fopen(path, "r"); if (!f) return 0;
  unsigned long v = 0; if (fscanf(f, "%lu", &v) != 1) v = 0; fclose(f); return static_cast<uint32_t>(v);
}
void writeU32(const char* path, uint32_t v) { FILE* f = fopen(path, "w"); if (!f) return; fprintf(f, "%lu\n", static_cast<unsigned long>(v)); fclose(f); }

// WiFi credentials storage
constexpr const char* kWifiSsidPath = "/littlefs/wifi_ssid.txt";
constexpr const char* kWifiPassPath = "/littlefs/wifi_pass.txt";

// ---- keyboard: F up, X down, Z left, C right (same as the Zero); also the printed arrow keys ; . , /
// Every press becomes a KeyEvent: the key for navigation, plus the typed character for the naming screen.
// Map a key character to its navigation equivalent
static Key mapNavKey(char c) {
  switch (c) {
    case 'z': case 'Z': case ',': return Key::Left;
    case 'c': case 'C': case '/': return Key::Right;
    case 'f': case 'F': case ';': return Key::Up;
    case 'x': case 'X': case '.': return Key::Down;
    case ' ': return Key::Enter;
    case '`': return Key::Esc;
    case '1': return Key::N1;
    case '2': return Key::N2;
    case '3': return Key::N3;
    case '4': return Key::N4;
    case 'm': case 'M': return Key::M;
    case 'q': case 'Q': return Key::Q;
    case 'r': case 'R': return Key::R;
    case 'n': case 'N': return Key::N;
    case 'k': case 'K': return Key::K;
    case 'v': case 'V': return Key::V;
    case 'u': case 'U': return Key::U;
    case 'w': case 'W': return Key::W;
    default: return Key::None;
  }
}

void collectKeys(std::vector<KeyEvent>& out, bool typing) {
  M5Cardputer.update();
  if (!M5Cardputer.Keyboard.isChange()) return;
  auto st = M5Cardputer.Keyboard.keysState();
  
  // Handle special keys first (same for both modes)
  if (st.enter) out.push_back({Key::Enter, 0});
  if (st.del) {
    if (typing) out.push_back({Key::Backspace, 0});
    else out.push_back({Key::Esc, 0});
  }
  if (st.tab) out.push_back({Key::Tab, 0});
  
  // Handle typed characters from word buffer
  for (char c : st.word) {
    if (typing) {
      // In typing mode, all printable chars go to text input
      if (c >= ' ' && c <= '~') out.push_back({Key::None, c});
    } else {
      // In navigation mode, map specific keys
      Key k = mapNavKey(c);
      if (k != Key::None) out.push_back({k, 0});
    }
  }
}

// ---- sound: synthesized tones, double-buffered because the speaker reads the buffer after playRaw returns
std::vector<int16_t> g_tone[2];
int g_toneIdx = 0;
void playAlert(EventKind kind, int volume) {
  if (kind != EventKind::Danger && M5Cardputer.Speaker.isPlaying()) return;
  g_toneIdx ^= 1;
  g_tone[g_toneIdx] = makeTone(kind, volume);
  M5Cardputer.Speaker.setVolume(80 + volume * 50);
  M5Cardputer.Speaker.playRaw(g_tone[g_toneIdx].data(), g_tone[g_toneIdx].size(), kToneRate, false, 1, -1, kind == EventKind::Danger);
}

uint32_t randomSeed() { return esp_random() ^ (static_cast<uint32_t>(micros()) << 7); }

// ---- display: push when the picture changed (track via dirty flag instead of expensive pixel hash)
bool g_dirty = true;
void present(const Canvas& c) {
  if (!g_dirty) return;
  g_dirty = false;
  M5Cardputer.Display.pushImage(0, 0, c.w(), c.h(), c.data());
}
}  // namespace

static AlertQueue g_alerts;
static std::unique_ptr<Engine> g_eng;
static std::unique_ptr<Ui> g_ui;
static std::unique_ptr<Canvas> g_canvas;
static std::unique_ptr<AdvSx1262Bus> g_bus;
static std::unique_ptr<Sx1262Radio> g_lora;
static std::unique_ptr<NimBleRadio> g_ble;
static std::unique_ptr<RadioManager> g_mgr;
static NmeaParser g_gps;
static uint32_t g_gpsLastByte = 0;
static OtaUpdater g_ota;
static uint32_t g_tickAcc = 0, g_lastMs = 0, g_lastPoll = 0, g_lastDraw = 0, g_lastSave = 0;
static bool g_fsOk = false;
static std::string g_note;

void saveWifiCredentials(const std::string& ssid, const std::string& pass) {
  if (!g_fsOk) return;
  FILE* f = fopen(kWifiSsidPath, "w");
  if (f) { fprintf(f, "%s\n", ssid.c_str()); fclose(f); }
  f = fopen(kWifiPassPath, "w");
  if (f) { fprintf(f, "%s\n", pass.c_str()); fclose(f); }
}

void loadWifiCredentials(std::string& ssid, std::string& pass) {
  ssid.clear(); pass.clear();
  if (!g_fsOk) return;
  FILE* f = fopen(kWifiSsidPath, "r");
  if (f) { char buf[64]; if (fgets(buf, sizeof buf, f)) { buf[strcspn(buf, "\n")] = 0; ssid = buf; } fclose(f); }
  f = fopen(kWifiPassPath, "r");
  if (f) { char buf[64]; if (fgets(buf, sizeof buf, f)) { buf[strcspn(buf, "\n")] = 0; pass = buf; } fclose(f); }
}

// Radio task runs on core 1 to avoid blocking the game loop
void radioTask(void* params) {
  while (true) {
    uint32_t now = millis();
    if (g_mgr) {
      g_mgr->service(now);
      // Process received packets immediately
      for (auto& f : g_mgr->takeReceived()) {
        g_eng->onPacket(f.data(), f.size(), wallSeconds());
      }
    }
    vTaskDelay(pdMS_TO_TICKS(500));  // Service radios every 500ms on separate core
  }
}

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  Serial.begin(115200);
  // The ST7789V2 panel has offset_rotation = 1, so the landscape 240x135 orientation is
  // setRotation(0) (and 2); 1/3 give the portrait 135x240 and garble the UI.
  M5Cardputer.Display.setRotation(0);
  M5Cardputer.Display.setSwapBytes(true);
  M5Cardputer.Display.fillScreen(0);
  
  // Initialize LED pin (GPIO 10)
  pinMode(10, OUTPUT);
  digitalWrite(10, HIGH);
  M5Cardputer.Display.setTextColor(0xFFFF);
  M5Cardputer.Display.drawString("Civilization", 8, 8);
  g_canvas.reset(new Canvas(kScreenW, kScreenH));

  // Try LittleFS without formatting first; format only as last resort.
  g_fsOk = LittleFS.begin(false);
  if (!g_fsOk) {
    Serial.println("LittleFS mount failed, trying format...");
    delay(100);  // Give the filesystem a moment to settle
    g_fsOk = LittleFS.begin(true);
  }
  if (!g_fsOk) {
    Serial.println("LittleFS still failing after format");
    g_note = "Storage unavailable: progress will not be saved";
  } else {
    Serial.println("LittleFS ready");
  }
  g_clockBase = g_fsOk ? readU32(kClockPath) : 0;
  g_clockBaseMs = millis();

  g_eng.reset(new Engine(randomSeed()));
  bool loaded = false;
  if (g_fsOk) {
    try {
      loaded = g_eng->loadFile(kSavePath);
    } catch (...) {
      Serial.println("Error loading save file");
    }
  }
  g_eng->log.sink = &g_alerts;
  if (g_fsOk) {
    try {
      g_eng->loadStoredUpdate(kUpdatePath);
    } catch (...) {
      Serial.println("Error loading update");
    }
  }
  uint32_t wall = wallSeconds(), last = g_fsOk ? readU32(kClockPath) : 0;
  if (loaded && last && wall > last && M5.Rtc.isEnabled()) {
    // Limit catch-up to avoid long delays on first boot after extended downtime
    uint32_t elapsed = wall - last;
    if (elapsed > 86400 * 7) elapsed = 86400;  // Cap at 1 day of catch-up
    g_eng->catchUp(elapsed, kSecondsPerTick);
  }
  if (!loaded) {
    g_eng->log.emitf(EventKind::Info, "A new people awaken in the Stone Age: %s", g_eng->civ.name.c_str());
  }
  g_alerts.q.clear();

  // Radio setup: BLE always on, LoRa added when Cap is detected (optimized probing)
  RadioPolicy policy; policy.mode = RadioMode::LoraPlusBle;
  policy.probeEveryMs = 5000;  // Probe every 5 seconds to minimize overhead
  g_mgr.reset(new RadioManager(policy));
  
  try {
    g_ble.reset(new NimBleRadio());
    if (g_ble) g_mgr->add(g_ble.get());
  } catch (...) {
    Serial.println("Error initializing BLE");
  }
  // LoRa: initialize objects and add to manager for auto-detection
  try {
    g_bus.reset(new AdvSx1262Bus());
    g_lora.reset(new Sx1262Radio(*g_bus, Sx1262Config()));
    if (g_lora) g_mgr->add(g_lora.get());
  } catch (...) {
    Serial.println("Error initializing LoRa objects");
  }
  // GPS serial - re-enabled now that performance is acceptable
  try {
    Serial2.begin(115200, SERIAL_8N1, kGpsRx, kGpsTx);
  } catch (...) {
    Serial.println("Error initializing GPS serial");
  }

  // Start radio task on core 1 (game loop runs on core 0)
  xTaskCreatePinnedToCore(radioTask, "radio", 4096, nullptr, 2, nullptr, 1);

  g_ui.reset(new Ui(*g_eng));
  g_ui->settings.sound = true;
  g_ui->settings.volume = 2;
  if (!loaded) {
    // New game: choose a name. Use shorter timeout for the prompt.
    g_ui->promptName(true, true);
  }
  g_lastMs = g_lastSave = millis();
  Serial.println("Setup complete");
}

static uint32_t lastUpdateMs = 0;
static bool g_ledDirty = true;

// Update LED based on game state and radio status (using GPIO pin 10)
void updateLed(const RadioInfo& ri) {
  static uint32_t lastBlinkMs = 0;
  static bool ledState = false;
  
  // Check for recent danger events in alerts queue
  bool hasDanger = false;
  for (const Event& e : g_alerts.q) {
    if (e.kind == EventKind::Danger) { hasDanger = true; break; }
  }
  
  uint32_t now = millis();
  if (hasDanger) {
    // Fast blink for danger
    if (now - lastBlinkMs > 150) {
      ledState = !ledState;
      digitalWrite(10, ledState);
      lastBlinkMs = now;
    }
  } else if (ri.lora || ri.ble) {
    // Slow blink when radio is active
    if (now - lastBlinkMs > 500) {
      ledState = !ledState;
      digitalWrite(10, ledState);
      lastBlinkMs = now;
    }
  } else {
    // Solid on for normal operation
    digitalWrite(10, HIGH);
  }
}

void loop() {
  uint32_t now = millis(), wall = wallSeconds();
  if (now - lastUpdateMs >= 200) { M5Cardputer.update(); lastUpdateMs = now; }
  const uint32_t tickMs = kSecondsPerTick * 1000u;
  g_tickAcc += now - g_lastMs; g_lastMs = now;
  bool ticked = false;
  for (int i = 0; g_tickAcc >= tickMs && i < 10; i++) { g_eng->tick(); g_tickAcc -= tickMs; ticked = true; }
  if (ticked) g_dirty = true;
  if (g_tickAcc > 10 * tickMs) g_tickAcc = 0;

  // Radio servicing is handled by the separate radio task on core 1
  if (now - g_lastPoll >= 1000) { g_eng->poll(wall); g_lastPoll = now; }
  for (auto& f : g_eng->takeOutbox()) g_mgr->send(f, now);

  // Read GPS data less frequently to reduce overhead
  if (now - lastUpdateMs >= 200 && Serial2.available()) {
    uint8_t gb[128];
    int n = Serial2.readBytes(gb, sizeof gb);
    if (n > 0) { g_gps.feed(gb, static_cast<size_t>(n), now); g_gpsLastByte = now; }
  }

  if (!g_alerts.q.empty()) g_dirty = true;
  for (const Event& e : g_alerts.q) {
    g_ui->toast(e.kind, e.text, now);
    if (g_ui->settings.sound) playAlert(e.kind, g_ui->settings.volume);
  }
  // Update LED based on alerts and radio status
  RadioInfo ledRi;
  ledRi.lora = g_mgr->active(RadioKind::Lora);
  ledRi.ble = g_mgr->active(RadioKind::Ble);
  updateLed(ledRi);
  g_alerts.q.clear();

  std::vector<KeyEvent> keys;
  collectKeys(keys, g_ui->textMode());
  bool quit = false;
  for (const KeyEvent& ev : keys) {
    if (g_ui->textMode() && ev.ch) { g_ui->handleChar(ev.ch); g_dirty = true; }
    else if (g_ui->handleKey(ev.key) == UiAction::Quit) quit = true;
    else g_dirty = true;
  }
  if (g_ui->takeSaveRequest() && g_fsOk) { g_eng->saveFile(kSavePath); writeU32(kClockPath, wallSeconds()); g_alerts.q.clear(); }
  // Handle chat send request
  if (g_ui->takeChatSendRequest()) {
    std::string msg = g_ui->chatBuffer();
    if (!msg.empty()) {
      g_eng->sendChat(msg);
      g_ui->toast(EventKind::Info, "Message sent", now);
    }
  }
  // Handle OTA update trigger
  static bool otaInProgress = false;
  if (!otaInProgress && g_ui->takeOtaUpdateRequest()) {
    std::string ssid, pass;
    loadWifiCredentials(ssid, pass);
    
    if (ssid.empty()) {
      g_ui->toast(EventKind::Danger, "No WiFi SSID configured", now);
    } else {
      OtaConfig config;
      config.ssid = String(ssid.c_str());
      config.password = String(pass.c_str());
      g_ota.setConfig(config);
      
      otaInProgress = true;
      M5Cardputer.Display.fillScreen(0);
      M5Cardputer.Display.drawString("Checking for updates...", 8, 8);
      
      if (g_ota.startUpdate()) {
        // If we get here, update failed
        String errMsg = "Update failed: " + g_ota.getError();
        M5Cardputer.Display.drawString(errMsg, 8, 24);
        g_ui->toast(EventKind::Danger, errMsg.c_str(), now);
      } else {
        // No update available or already up to date
        std::string msg = "Already up to date";
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Info, msg, now);
      }
      otaInProgress = false;
      g_dirty = true;
    }
  }
  
  // Handle WiFi test trigger
  static bool wifiTestInProgress = false;
  if (!wifiTestInProgress && g_ui->takeWifiTestRequest()) {
    std::string ssid, pass;
    loadWifiCredentials(ssid, pass);
    
    if (ssid.empty()) {
      g_ui->toast(EventKind::Danger, "No WiFi SSID configured", now);
    } else {
      wifiTestInProgress = true;
      M5Cardputer.Display.fillScreen(0);
      M5Cardputer.Display.drawString("Testing WiFi connection...", 8, 8);
      
      // Attempt to connect
      WiFi.mode(WIFI_STA);
      WiFi.begin(ssid.c_str(), pass.c_str());
      
      int attempts = 0;
      bool connected = false;
      while (WiFi.status() != WL_CONNECTED && attempts < 30) {
        delay(500);
        attempts++;
      }
      
      if (WiFi.status() == WL_CONNECTED) {
        std::string msg = "Connected to WiFi: " + ssid;
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Info, msg, now);
      } else {
        std::string msg = "Failed to connect to: " + ssid;
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Danger, msg, now);
      }
      
      WiFi.disconnect();
      wifiTestInProgress = false;
      g_dirty = true;
    }
  }
  
  if (quit) {                                              // there is no "exit" on a microcontroller: save, blank, and sleep until a key
    if (g_fsOk) { g_eng->saveFile(kSavePath); writeU32(kClockPath, wallSeconds()); }
    M5Cardputer.Display.fillScreen(0);
    M5Cardputer.Display.drawString("Saved. Press any key.", 8, 8);
    while (true) { M5Cardputer.update(); if (M5Cardputer.Keyboard.isPressed()) break; delay(50); }
    g_dirty = true;
  }

  // Force animation updates by periodically marking as dirty
  if (now - g_lastDraw >= 150) g_dirty = true;
  bool shouldDraw = g_dirty;
  if (shouldDraw) {
    g_lastDraw = now;
    RadioInfo ri;
    ri.status = g_mgr->status(); ri.lora = g_mgr->active(RadioKind::Lora); ri.ble = g_mgr->active(RadioKind::Ble);
    ri.droppedFrames = g_mgr->dropped();
    // Read battery level
    try {
      int pct = M5Cardputer.Power.getBatteryLevel();
      if (pct >= 0 && pct <= 100) ri.batteryPct = pct;
    } catch (...) {}
    ri.gpsAlive = now - g_gpsLastByte < 5000 && g_gpsLastByte != 0;
    ri.gpsFix = ri.gpsAlive && g_gps.fix().valid; ri.lat = g_gps.fix().lat; ri.lon = g_gps.fix().lon; ri.sats = g_gps.fix().sats;
    if (!ri.ble && !g_ble->lastError().empty()) ri.note = "Bluetooth: " + g_ble->lastError();
    else if (!ri.lora && !g_lora->lastError().empty()) ri.note = "LoRa: " + g_lora->lastError();
    if (!g_note.empty()) ri.note += (ri.note.empty() ? "" : "  ") + g_note;
    g_ui->render(*g_canvas, now, wall, ri);
    present(*g_canvas);
  }

  if (now - g_lastSave >= 60000 && g_fsOk) {
    g_eng->saveFile(kSavePath);
    writeU32(kClockPath, wall);
    g_lastSave = now;
  }
  delay(50);  // Reduced loop frequency to lower CPU load and improve responsiveness
}
