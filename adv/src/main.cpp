// Civilization for the M5Stack Cardputer-Adv (ESP32-S3).
// Same game core, UI, radio manager and SX1262 driver as the CardputerZero build; only the glue differs:
//   screen  -> M5GFX (240x135)      keys -> Cardputer keyboard      sound -> M5 speaker
//   LoRa    -> Cap LoRa-1262 via AdvSx1262Bus      Bluetooth -> NimBLE      saves -> LittleFS
#include <Arduino.h>
#include <LittleFS.h>
#include <SPIFFS.h>
#include <nvs_flash.h>
#include <nvs.h>
#include "esp_partition.h"
#include <M5Cardputer.h>
#include <M5Unified.h>
#include "utility/led/LED_Strip_Class.hpp"
#include "utility/led/LED_Base.hpp"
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
// Filesystem paths - will be set at runtime based on mount detection
const char* kSavePath = nullptr;
const char* kClockPath = nullptr;
const char* kUpdatePath = nullptr;
const char* kWifiPath = nullptr;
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

// WiFi credentials storage using NVS (works with M5 Launcher)
static bool g_nvsOk = false;
static bool g_fsOk = false;

// Detect filesystem path scheme (M5 Launcher vs direct flash)
void detectFsPaths() {
  // Try M5 Launcher paths first
  FILE* f = fopen("/littlefs/fs_test.txt", "w");
  if (f) {
    fprintf(f, "test\n");
    fclose(f);
    kSavePath = "/littlefs/save.bin";
    kClockPath = "/littlefs/lastrun";
    kUpdatePath = "/littlefs/update.czpack";
    kWifiPath = "/littlefs/wifi.json";
    Serial.println("Using M5 Launcher filesystem paths (/littlefs/)");
    return;
  }
  // Fall back to direct flash paths
  f = fopen("/fs_test.txt", "w");
  if (f) {
    fprintf(f, "test\n");
    fclose(f);
    kSavePath = "/save.bin";
    kClockPath = "/lastrun";
    kUpdatePath = "/update.czpack";
    kWifiPath = "/wifi.json";
    Serial.println("Using direct flash filesystem paths (/)");
    return;
  }
  // Default to M5 Launcher paths
  kSavePath = "/littlefs/save.bin";
  kClockPath = "/littlefs/lastrun";
  kUpdatePath = "/littlefs/update.czpack";
  kWifiPath = "/littlefs/wifi.json";
  Serial.println("Defaulting to M5 Launcher filesystem paths");
}

void initNvs() {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    // NVS partition was truncated and needs to be initialized
    nvs_flash_erase();
    err = nvs_flash_init();
  }
  if (err == ESP_OK) {
    g_nvsOk = true;
    Serial.println("NVS initialized successfully");
  } else {
    Serial.printf("NVS init failed: %d\n", err);
  }
}

bool saveWifiCredentials(const std::string& ssid, const std::string& pass) {
  bool nvsSaved = false;
  bool fsSaved = false;
  
  // Save to NVS
  if (g_nvsOk) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi", NVS_READWRITE, &handle);
    if (err == ESP_OK) {
      size_t ssid_len = ssid.length() + 1;
      err = nvs_set_blob(handle, "ssid", ssid.c_str(), ssid_len);
      if (err == ESP_OK) {
        size_t pass_len = pass.length() + 1;
        err = nvs_set_blob(handle, "pass", pass.c_str(), pass_len);
      }
      if (err == ESP_OK) {
        err = nvs_commit(handle);
      }
      nvs_close(handle);
      
      if (err == ESP_OK) {
        nvsSaved = true;
        Serial.println("WiFi credentials saved to NVS");
      } else {
        Serial.printf("NVS save failed: %d\n", err);
      }
    } else {
      Serial.printf("NVS open failed: %d\n", err);
    }
  }
  
  // Also save to filesystem for M5 Launcher compatibility
  if (g_fsOk && kWifiPath) {
    FILE* f = fopen(kWifiPath, "w");
    if (f) {
      fprintf(f, "{\"ssid\":\"%s\",\"pass\":\"%s\"}\n", ssid.c_str(), pass.c_str());
      fclose(f);
      fsSaved = true;
      Serial.println("WiFi credentials saved to filesystem");
    } else {
      Serial.printf("Failed to open %s for writing\n", kWifiPath);
    }
  }
  
  return nvsSaved || fsSaved;
}

void loadWifiCredentials(std::string& ssid, std::string& pass) {
  ssid.clear();
  pass.clear();
  
  // Try NVS first
  if (g_nvsOk) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi", NVS_READONLY, &handle);
    if (err == ESP_OK) {
      size_t ssid_len = 64;
      char ssid_buf[64];
      err = nvs_get_blob(handle, "ssid", ssid_buf, &ssid_len);
      if (err == ESP_OK) {
        ssid_buf[ssid_len - 1] = '\0';
        ssid = std::string(ssid_buf);
      }
      
      size_t pass_len = 64;
      char pass_buf[64];
      err = nvs_get_blob(handle, "pass", pass_buf, &pass_len);
      if (err == ESP_OK) {
        pass_buf[pass_len - 1] = '\0';
        pass = std::string(pass_buf);
      }
      
      nvs_close(handle);
      
      if (!ssid.empty()) {
        Serial.println("WiFi credentials loaded from NVS");
        return;
      }
    } else {
      Serial.printf("NVS open for read failed: %d\n", err);
    }
  }
  
  // Fall back to filesystem
  if (g_fsOk && kWifiPath) {
    FILE* f = fopen(kWifiPath, "r");
    if (f) {
      char line[256];
      if (fgets(line, sizeof(line), f)) {
        fclose(f);
        // Simple JSON parsing: find ssid and pass values
        std::string json(line);
        size_t ssidStart = json.find("\"ssid\":\"");
        if (ssidStart != std::string::npos) {
          ssidStart += 8;  // Skip past "ssid":" 
          size_t ssidEnd = json.find("\"", ssidStart);
          if (ssidEnd != std::string::npos) {
            ssid = json.substr(ssidStart, ssidEnd - ssidStart);
          }
        }
        
        size_t passStart = json.find("\"pass\":\"");
        if (passStart != std::string::npos) {
          passStart += 8;  // Skip past "pass":" 
          size_t passEnd = json.find("\"", passStart);
          if (passEnd != std::string::npos) {
            pass = json.substr(passStart, passEnd - passStart);
          }
        }
        
        if (!ssid.empty()) {
          Serial.println("WiFi credentials loaded from filesystem");
          return;
        }
      } else {
        fclose(f);
      }
    } else {
      Serial.printf("Failed to open %s for reading\n", kWifiPath);
    }
  }
}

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
static std::string g_note;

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

// Helper: set LED to blue for radio online indicator
static void ledBlueFlash() {
  M5.Led.setColor(0, 0, 0, 255);  // Blue (index, r, g, b) - WS2812 uses GRB order
  M5.Led.display();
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
  // Stamp-S3A: RGB LED shares power with display backlight - must be at full brightness
  M5Cardputer.Display.setBrightness(255);
  
  // Enable RGB LED power supply (Stamp-S3A requires GPIO38 high before controlling WS2812)
  pinMode(38, OUTPUT);
  digitalWrite(38, HIGH);
  
  // Initialize RMT bus for WS2812 RGB LED on data pin G21
  auto busled = std::make_shared<m5::LedBus_RMT>();
  auto buscfg = busled->getConfig();
  buscfg.pin_data = 21;
  busled->setConfig(buscfg);
  
  // Configure LED strip (1 LED, 3 bytes/LED, GRB order for WS2812)
  auto led_strip = std::make_shared<m5::LED_Strip_Class>();
  auto ledcfg = led_strip->getConfig();
  ledcfg.led_count = 1;
  ledcfg.byte_per_led = 3;
  ledcfg.color_order = m5::LED_Strip_Class::config_t::color_order_grb;
  led_strip->setConfig(ledcfg);
  led_strip->setBus(busled);
  M5.Led.setLedInstance(led_strip);
  M5.Led.begin();
  
  // Spectrum boot effect: rainbow color cycle during title screen
  for (int hue = 0; hue < 360; hue += 15) {
    float h = hue / 360.0f;
    float s = 1.0f, v = 0.4f;
    // HSV to RGB conversion
    int i = static_cast<int>(h * 6);
    float f = h * 6 - i;
    float p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    uint8_t r, g, b;
    switch (i % 6) {
      case 0: r = static_cast<uint8_t>(v * 255); g = static_cast<uint8_t>(t * 255); b = static_cast<uint8_t>(p * 255); break;
      case 1: r = static_cast<uint8_t>(q * 255); g = static_cast<uint8_t>(v * 255); b = static_cast<uint8_t>(p * 255); break;
      case 2: r = static_cast<uint8_t>(p * 255); g = static_cast<uint8_t>(v * 255); b = static_cast<uint8_t>(t * 255); break;
      case 3: r = static_cast<uint8_t>(p * 255); g = static_cast<uint8_t>(q * 255); b = static_cast<uint8_t>(v * 255); break;
      case 4: r = static_cast<uint8_t>(t * 255); g = static_cast<uint8_t>(p * 255); b = static_cast<uint8_t>(v * 255); break;
      default: r = static_cast<uint8_t>(v * 255); g = static_cast<uint8_t>(p * 255); b = static_cast<uint8_t>(q * 255); break;
    }
    M5.Led.setColor(0, r, g, b);
    M5.Led.display();
    delay(30);
  }
  // Turn off LED after boot effect
  M5.Led.setColor(0, 0, 0, 0);
  M5.Led.display();
  
  M5Cardputer.Display.setTextColor(0xFFFF);
  M5Cardputer.Display.drawString("Civilization", 8, 8);
  g_canvas.reset(new Canvas(kScreenW, kScreenH));

  // Check for data partitions
  Serial.println("=== Checking Partitions ===");
  const esp_partition_t* lfs_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x82, nullptr);  // LittleFS subtype
  if (lfs_part) {
    Serial.printf("Found LittleFS partition: '%s' at 0x%lx size %lu\n", lfs_part->label, (unsigned long)lfs_part->address, (unsigned long)lfs_part->size);
  } else {
    Serial.println("No LittleFS partition found");
  }
  
  const esp_partition_t* spiffs_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  if (spiffs_part) {
    Serial.printf("Found SPIFFS partition: '%s' at 0x%lx size %lu\n", spiffs_part->label, (unsigned long)spiffs_part->address, (unsigned long)spiffs_part->size);
  } else {
    Serial.println("No SPIFFS partition found");
  }
  
  const esp_partition_t* nvs_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, nullptr);
  if (nvs_part) {
    Serial.printf("Found NVS partition: '%s' at 0x%lx size %lu\n", nvs_part->label, (unsigned long)nvs_part->address, (unsigned long)nvs_part->size);
  } else {
    Serial.println("No NVS partition found");
  }
  Serial.println("=== End Partition Check ===");
  
  // Try LittleFS without formatting first; format only as last resort.
  Serial.println("=== FILESYSTEM INITIALIZATION ===");
  Serial.println("Attempting to mount LittleFS...");
  g_fsOk = LittleFS.begin(false);
  if (!g_fsOk) {
    Serial.println("LittleFS mount failed, trying format...");
    delay(100);  // Give the filesystem a moment to settle
    g_fsOk = LittleFS.begin(true);
  }
  if (!g_fsOk) {
    Serial.println("LittleFS still failing after format - trying SPIFFS instead");
    // Try SPIFFS as fallback (different partition layout)
    g_fsOk = SPIFFS.begin(false);
    if (!g_fsOk) {
      Serial.println("SPIFFS mount failed, trying format...");
      delay(100);
      g_fsOk = SPIFFS.begin(true);
    }
    if (g_fsOk) {
      Serial.println("SPIFFS mounted successfully - using SPIFFS for saves");
      // Use SPIFFS paths
      kSavePath = "/save.bin";
      kClockPath = "/lastrun";
      kUpdatePath = "/update.czpack";
    } else {
      Serial.println("Both LittleFS and SPIFFS failed");
      g_note = "Storage unavailable: progress will not be saved";
    }
  } else {
    // Test that we can actually write and read files
    FILE* test_f = fopen("/fs_test.txt", "w");
    if (test_f) {
      fprintf(test_f, "test\n");
      fclose(test_f);
      test_f = fopen("/fs_test.txt", "r");
      if (test_f) {
        char buf[16];
        if (fgets(buf, sizeof buf, test_f)) {
          Serial.println("LittleFS ready and functional");
        } else {
          Serial.println("LittleFS mounted but read failed");
          g_note = "Storage issue: reads may fail";
        }
        fclose(test_f);
      } else {
        Serial.println("LittleFS mounted but could not reopen for read");
        g_note = "Storage issue: file access unreliable";
      }
    } else {
      Serial.println("LittleFS mounted but write failed");
      g_note = "Storage issue: writes may fail";
    }
  }
  Serial.printf("Filesystem status: %s\n", g_fsOk ? "OK" : "FAILED");
  
  // Detect which filesystem path scheme works
  if (g_fsOk) {
    detectFsPaths();
  }
  
  // Initialize NVS for WiFi credential storage (works with M5 Launcher)
  initNvs();
  
  g_clockBase = g_fsOk ? readU32(kClockPath) : 0;
  g_clockBaseMs = millis();

  g_eng.reset(new Engine(randomSeed()));
  bool loaded = false;
  if (g_fsOk) {
    try {
      Serial.printf("Attempting to load existing game from %s\n", kSavePath);
      loaded = g_eng->loadFile(kSavePath);
      if (loaded) {
        Serial.println("Successfully loaded saved game");
      } else {
        Serial.println("No saved game found or failed to load - starting new game");
      }
    } catch (...) {
      Serial.println("Error loading save file");
    }
  } else {
    Serial.println("Filesystem not available - cannot load saved game");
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
  
  // Set up LED indicator for radio status changes
  bool bleWasOnline = false, loraWasOnline = false;
  g_mgr->onStatusChange = [&](const std::string& status) {
    bool bleNow = (status.find("Bluetooth") != std::string::npos);
    bool loraNow = (status.find("LoRa") != std::string::npos);
    
    // Blue flash when Bluetooth comes online
    if (bleNow && !bleWasOnline) {
      ledBlueFlash();
    }
    bleWasOnline = bleNow;
    
    // Blue flash when LoRa comes online
    if (loraNow && !loraWasOnline) {
      ledBlueFlash();
    }
    loraWasOnline = loraNow;
  };
  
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
  
  // Load WiFi credentials from persistent storage
  if (g_fsOk) {
    std::string ssid, pass;
    loadWifiCredentials(ssid, pass);
    if (!ssid.empty()) {
      g_ui->settings.wifiSsid = ssid;
      g_ui->settings.wifiPassword = pass;
    }
  }
  if (!loaded) {
    // New game: choose a name. Use shorter timeout for the prompt.
    g_ui->promptName(true, true);
  }
  g_lastMs = g_lastSave = millis();
  Serial.println("Setup complete");
}

static uint32_t lastUpdateMs = 0;
static bool g_ledDirty = true;

// LED notification patterns
enum LedPattern { LED_SOLID, LED_BLINK_SLOW, LED_BLINK_FAST, LED_DOUBLE_BLINK, LED_TRIPLE_BLINK };
struct LedNotification {
  LedPattern pattern;
  uint32_t durationMs;
  uint32_t startMs;
};
static std::deque<LedNotification> g_ledQueue;

void triggerLed(LedPattern pattern, uint32_t durationMs = 3000) {
  g_ledQueue.push_back({pattern, durationMs, millis()});
}

// Update LED based on game state and radio status (using M5.Led RGB API)
void updateLed(const RadioInfo& ri) {
  static uint32_t lastBlinkMs = 0;
  static bool ledState = false;
  
  uint32_t now = millis();
  
  // Check for queued LED notifications first
  if (!g_ledQueue.empty()) {
    LedNotification& notif = g_ledQueue.front();
    uint32_t elapsed = now - notif.startMs;
    
    if (elapsed >= notif.durationMs) {
      // Notification complete, remove it and turn off LED
      g_ledQueue.pop_front();
      M5.Led.setColor(0, 0, 0, 0);
      M5.Led.display();
    } else {
      // Execute the notification pattern using RGB colors
      switch (notif.pattern) {
        case LED_SOLID:
          M5.Led.setColor(0, 0, 255, 0);  // Green solid for success
          break;
        case LED_BLINK_FAST:  // Danger: fast blink red
          if (now - lastBlinkMs > 150) {
            ledState = !ledState;
            M5.Led.setColor(0, ledState ? 255 : 0, 0, 0);  // Red blink
            lastBlinkMs = now;
          }
          break;
        case LED_BLINK_SLOW:  // Radio active: slow blink blue
          if (now - lastBlinkMs > 500) {
            ledState = !ledState;
            M5.Led.setColor(0, 0, 0, ledState ? 255 : 0);  // Blue blink
            lastBlinkMs = now;
          }
          break;
        case LED_DOUBLE_BLINK:  // Milestone/Discovery - yellow double blink
          if (elapsed < 200 || (elapsed > 400 && elapsed < 600)) {
            M5.Led.setColor(0, 255, 255, 0);  // Yellow on
          } else {
            M5.Led.setColor(0, 0, 0, 0);  // Off
          }
          break;
        case LED_TRIPLE_BLINK:  // Alliance - cyan triple blink
          if (elapsed < 150 || (elapsed > 300 && elapsed < 450) || (elapsed > 600 && elapsed < 750)) {
            M5.Led.setColor(0, 0, 255, 255);  // Cyan on
          } else {
            M5.Led.setColor(0, 0, 0, 0);  // Off
          }
          break;
      }
      M5.Led.display();
      return;  // Don't fall through to default behavior
    }
  }
  
  // Default behavior: check for danger events in alerts queue
  bool hasDanger = false;
  for (const Event& e : g_alerts.q) {
    if (e.kind == EventKind::Danger) { hasDanger = true; break; }
  }
  
  if (hasDanger) {
    // Fast blink red for danger
    if (now - lastBlinkMs > 150) {
      ledState = !ledState;
      M5.Led.setColor(0, ledState ? 255 : 0, 0, 0);
      lastBlinkMs = now;
    }
  } else if (ri.lora || ri.ble) {
    // Slow blink blue when radio is active
    if (now - lastBlinkMs > 500) {
      ledState = !ledState;
      M5.Led.setColor(0, 0, 0, ledState ? 255 : 0);
      lastBlinkMs = now;
    }
  } else {
    // Solid green for normal operation
    M5.Led.setColor(0, 0, 128, 0);  // Dim green
  }
  M5.Led.display();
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
    
    // Trigger LED notifications based on event kind
    switch (e.kind) {
      case EventKind::Danger:
        triggerLed(LED_BLINK_FAST, 5000);  // Fast blink for 5 seconds
        break;
      case EventKind::Milestone:
        triggerLed(LED_DOUBLE_BLINK, 3000);  // Double blink for era changes/tech discoveries
        break;
      case EventKind::Discovery:
        triggerLed(LED_TRIPLE_BLINK, 3000);  // Triple blink for new civilization discovered
        break;
      case EventKind::Alliance:
        triggerLed(LED_DOUBLE_BLINK, 2000);  // Double blink for alliance events
        break;
      default:
        break;  // Info events don't trigger LED
    }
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
  if (g_ui->takeSaveRequest()) {
    Serial.println("Save request received from UI");
    if (g_fsOk) {
      bool saved = g_eng->saveFile(kSavePath);
      if (saved) {
        writeU32(kClockPath, wallSeconds());
        Serial.println("Game saved successfully");
      } else {
        Serial.printf("Failed to save game to %s\n", kSavePath);
      }
    } else {
      Serial.println("Cannot save: filesystem not available");
    }
    g_alerts.q.clear();
  }
  // Handle chat send request
  if (g_ui->takeChatSendRequest()) {
    std::string msg = g_ui->chatBuffer();
    if (!msg.empty()) {
      g_eng->sendChat(msg);
      g_ui->toast(EventKind::Info, "Message sent", now);
    }
  }
  // Handle WiFi save trigger
  if (g_ui->takeWifiSaveRequest()) {
    bool saved = saveWifiCredentials(g_ui->settings.wifiSsid, g_ui->settings.wifiPassword);
    if (!saved) {
      g_ui->toast(EventKind::Danger, "Failed to save WiFi credentials", now);
    } else {
      Serial.println("WiFi credentials saved successfully");
    }
    // Now test the connection
    std::string ssid = g_ui->settings.wifiSsid;
    std::string pass = g_ui->settings.wifiPassword;
    
    if (!ssid.empty()) {
      M5Cardputer.Display.fillScreen(0);
      M5Cardputer.Display.drawString("Testing WiFi connection...", 8, 8);
      
      // LED: slow blink while connecting
      triggerLed(LED_BLINK_SLOW, 15000);
      
      // Attempt to connect
      WiFi.mode(WIFI_STA);
      WiFi.begin(ssid.c_str(), pass.c_str());
      
      int attempts = 0;
      while (WiFi.status() != WL_CONNECTED && attempts < 30) {
        delay(500);
        attempts++;
      }
      
      if (WiFi.status() == WL_CONNECTED) {
        std::string msg = "Connected to WiFi: " + ssid;
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Info, msg, now);
        // LED: solid on for success
        triggerLed(LED_SOLID, 3000);
      } else {
        std::string msg = "Failed to connect to: " + ssid;
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Danger, msg, now);
        // LED: fast blink for failure
        triggerLed(LED_BLINK_FAST, 3000);
      }
      
      WiFi.disconnect();
    }
    g_dirty = true;
  }
  
  // Handle OTA update trigger
  static bool otaInProgress = false;
  if (!otaInProgress && g_ui->takeOtaUpdateRequest()) {
    std::string ssid, pass;
    loadWifiCredentials(ssid, pass);
    
    if (ssid.empty()) {
      if (!g_nvsOk) {
        g_ui->toast(EventKind::Danger, "NVS storage unavailable", now);
      } else {
        g_ui->toast(EventKind::Danger, "No WiFi SSID configured - set it in Settings", now);
      }
    } else {
      OtaConfig config;
      config.ssid = String(ssid.c_str());
      config.password = String(pass.c_str());
      g_ota.setConfig(config);
      
      otaInProgress = true;
      M5Cardputer.Display.fillScreen(0);
      M5Cardputer.Display.drawString("Checking for updates...", 8, 8);
      
      // LED: slow blink while checking for updates
      triggerLed(LED_BLINK_SLOW, 30000);
      
      if (g_ota.startUpdate()) {
        // Update successful - device will reboot automatically
        std::string msg = "Update installed! Rebooting...";
        M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
        g_ui->toast(EventKind::Info, msg, now);
        // LED: fast blink during flashing (will reboot before this completes)
        triggerLed(LED_BLINK_FAST, 10000);
      } else {
        // Update failed or no update available
        String errMsg = g_ota.getError();
        if (errMsg == "") {
          std::string msg = "Already up to date";
          M5Cardputer.Display.drawString(msg.c_str(), 8, 24);
          g_ui->toast(EventKind::Info, msg, now);
          // LED: solid on for success
          triggerLed(LED_SOLID, 3000);
        } else {
          M5Cardputer.Display.drawString(errMsg, 8, 24);
          g_ui->toast(EventKind::Danger, errMsg.c_str(), now);
          // LED: fast blink for failure
          triggerLed(LED_BLINK_FAST, 3000);
        }
      }
      otaInProgress = false;
      g_dirty = true;
    }
  }
  

  
  if (quit) {                                              // there is no "exit" on a microcontroller: save, blank, and sleep until a key
    if (g_fsOk) {
      bool saved = g_eng->saveFile(kSavePath);
      if (saved) {
        writeU32(kClockPath, wallSeconds());
        Serial.println("Game saved on quit");
      } else {
        Serial.printf("Failed to save game on quit to %s\n", kSavePath);
      }
    }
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
    bool saved = g_eng->saveFile(kSavePath);
    if (saved) {
      writeU32(kClockPath, wall);
      Serial.println("Auto-saved game");
    } else {
      Serial.printf("Failed to auto-save game to %s\n", kSavePath);
    }
    g_lastSave = now;
  }
  delay(50);  // Reduced loop frequency to lower CPU load and improve responsiveness
}
