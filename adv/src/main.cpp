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

#include <FastLED.h>
#include <time.h>
#include <memory>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "../../app/tones.h"
#include "../../app/ui.h"
#include "../../radio/gps.h"
#include "../../radio/radio_manager.h"
#include "../../radio/sx1262.h"
#include "adv_ble.h"
#include "adv_bus.h"


using namespace cz;

namespace {
constexpr int kScreenW = 240, kScreenH = 135;
constexpr uint32_t kSecondsPerTick = 60;                 // same game speed as the Zero
// Filesystem paths - will be set at runtime based on mount detection
const char* kSavePath = nullptr;
const char* kClockPath = nullptr;
const char* kUpdatePath = nullptr;

constexpr int kGpsRx = 15, kGpsTx = 13;                  // Cap LoRa-1262 GPS UART (M5Stack's page lists G15/G13; if no data, swap these two)

struct AlertQueue : IAlertSink {
  std::vector<Event> q;
  void notify(const Event& e) override { q.push_back(e); }
};

// Global LED array for FastLED
CRGB leds[1];

// Global radio status variables for onStatusChange callback
static bool g_bleWasOnline = false;
static bool g_loraWasOnline = false;

// Mutex to protect shared state between radio task and main loop
static SemaphoreHandle_t g_radioMutex = nullptr;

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

    Serial.println("Using direct flash filesystem paths (/)");
    return;
  }
  // Default to M5 Launcher paths
  kSavePath = "/littlefs/save.bin";
  kClockPath = "/littlefs/lastrun";
  kUpdatePath = "/littlefs/update.czpack";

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

// NVS game save/load
static const char* kNvsNamespace = "civsave";
static const char* kNvsKeyGame = "game";
static const size_t kNvsSaveSize = 4096;  // max NVS blob size

bool saveGameToNvs(const std::vector<uint8_t>& data) {
  if (!g_nvsOk) return false;
  if (data.size() > kNvsSaveSize) {
    Serial.println("Game save too large for NVS");
    return false;
  }
  
  nvs_handle_t handle;
  esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    Serial.printf("NVS open failed: %d\n", err);
    return false;
  }
  
  err = nvs_set_blob(handle, kNvsKeyGame, data.data(), data.size());
  if (err != ESP_OK) {
    Serial.printf("NVS set_blob failed: %d\n", err);
    nvs_close(handle);
    return false;
  }
  
  err = nvs_commit(handle);
  nvs_close(handle);
  
  if (err != ESP_OK) {
    Serial.printf("NVS commit failed: %d\n", err);
    return false;
  }
  
  Serial.printf("Game saved to NVS (%zu bytes)\n", data.size());
  return true;
}

bool loadGameFromNvs(std::vector<uint8_t>& data) {
  if (!g_nvsOk) return false;
  
  nvs_handle_t handle;
  esp_err_t err = nvs_open(kNvsNamespace, NVS_READONLY, &handle);
  if (err != ESP_OK) {
    Serial.printf("NVS open failed: %d\n", err);
    return false;
  }
  
  size_t len = kNvsSaveSize;
  std::vector<uint8_t> buf(len);
  err = nvs_get_blob(handle, kNvsKeyGame, buf.data(), &len);
  nvs_close(handle);
  
  if (err != ESP_OK) {
    Serial.printf("NVS get_blob failed: %d\n", err);
    return false;
  }
  
  data.assign(buf.begin(), buf.begin() + len);
  Serial.printf("Game loaded from NVS (%zu bytes)\n", len);
  return true;
}

// UI settings persistence (LED notifications, sound, volume)
bool saveUiSettings(const UiSettings& s) {
  if (!g_nvsOk) return false;
  
  nvs_handle_t handle;
  esp_err_t err = nvs_open("uisettings", NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    Serial.printf("NVS open failed: %d\n", err);
    return false;
  }
  
  // Save ledNotifications as u8
  uint8_t led = s.ledNotifications ? 1 : 0;
  err = nvs_set_u8(handle, "led", led);
  if (err != ESP_OK) {
    Serial.printf("NVS set led failed: %d\n", err);
    nvs_close(handle);
    return false;
  }
  
  // Save sound as u8
  uint8_t snd = s.sound ? 1 : 0;
  err = nvs_set_u8(handle, "sound", snd);
  if (err == ESP_OK) {
    // Save volume as u8
    err = nvs_set_u8(handle, "vol", static_cast<uint8_t>(s.volume));
  }
  
  if (err == ESP_OK) {
    err = nvs_commit(handle);
    if (err == ESP_OK) {
      Serial.println("UI settings saved to NVS");
    }
  }
  
  nvs_close(handle);
  return err == ESP_OK;
}

void loadUiSettings(UiSettings& s) {
  if (!g_nvsOk) return;
  
  nvs_handle_t handle;
  esp_err_t err = nvs_open("uisettings", NVS_READONLY, &handle);
  if (err != ESP_OK) {
    return;  // No saved settings, use defaults
  }
  
  uint8_t led;
  err = nvs_get_u8(handle, "led", &led);
  if (err == ESP_OK) {
    s.ledNotifications = led != 0;
  }
  
  uint8_t snd;
  err = nvs_get_u8(handle, "sound", &snd);
  if (err == ESP_OK) {
    s.sound = snd != 0;
  }
  
  uint8_t vol;
  err = nvs_get_u8(handle, "vol", &vol);
  if (err == ESP_OK) {
    s.volume = vol;
  }
  
  nvs_close(handle);
  Serial.println("UI settings loaded from NVS");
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
      // In typing mode, ESC (backtick) exits prompts
      if (c == '`') { out.push_back({Key::Esc, 0}); break; }
      // All other printable chars go to text input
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
static uint32_t g_tickAcc = 0, g_lastMs = 0, g_lastPoll = 0, g_lastDraw = 0, g_lastSave = 0;
static std::string g_note;

// Radio task runs on core 1 to avoid blocking the game loop
void radioTask(void* params) {
  while (true) {
    uint32_t now = millis();
    if (g_mgr && g_radioMutex) {
      // Protect shared state with mutex
      xSemaphoreTake(g_radioMutex, portMAX_DELAY);
      try {
        g_mgr->service(now);
        // Process received packets immediately
        std::vector<std::vector<uint8_t>> frames = g_mgr->takeReceived();
        for (auto& f : frames) {
          if (g_eng) {
            g_eng->onPacket(f.data(), f.size(), wallSeconds());
          }
        }
      } catch (...) {
        // Ignore exceptions in radio task
      }
      xSemaphoreGive(g_radioMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(500));  // Service radios every 500ms on separate core
  }
}

// Helper: set LED to blue for radio online indicator
static void ledBlueFlash() {
  leds[0] = CRGB::Blue;
  FastLED.show();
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
  
  // Initialize FastLED for WS2812 RGB LED on pin 21 (GRB color order)
  FastLED.addLeds<WS2812B, 21, GRB>(leds, 1);
  FastLED.setBrightness(100);
  
  // Spectrum boot effect: rainbow color cycle during title screen
  for (int hue = 0; hue < 360; hue += 15) {
    leds[0] = CHSV(hue, 255, 100);  // Full saturation, medium brightness
    FastLED.show();
    delay(30);
  }
  // Startup sequence: blink blue 3 times to verify LoRa/BLE
  for (int i = 0; i < 3; i++) {
    leds[0] = CRGB::Blue;
    FastLED.show();
    delay(300);
    leds[0] = CRGB::Black;
    FastLED.show();
    delay(200);
  }
  // Steady green indicates ready and operational
  leds[0] = CRGB::Green;
  FastLED.show();
  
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
  
  // Initialize NVS for persistent storage
  initNvs();
  
  g_clockBase = g_fsOk ? readU32(kClockPath) : 0;
  g_clockBaseMs = millis();

  g_eng.reset(new Engine(randomSeed()));
  bool loaded = false;
  
  // Try NVS first (works with M5 Launcher)
  if (g_nvsOk) {
    try {
      Serial.println("Attempting to load existing game from NVS");
      std::vector<uint8_t> nvsData;
      if (loadGameFromNvs(nvsData)) {
        loaded = g_eng->deserialize(nvsData);
        if (loaded) {
          Serial.println("Successfully loaded saved game from NVS");
        }
      }
    } catch (...) {
      Serial.println("Error loading save from NVS");
    }
  }
  
  // If NVS failed, try filesystem
  if (!loaded && g_fsOk) {
    try {
      Serial.printf("Attempting to load existing game from %s\n", kSavePath);
      loaded = g_eng->loadFile(kSavePath);
      if (loaded) {
        Serial.println("Successfully loaded saved game from filesystem");
      } else {
        Serial.println("No saved game found or failed to load - starting new game");
      }
    } catch (...) {
      Serial.println("Error loading save file");
    }
  } else if (!loaded) {
    Serial.println("No saved game found - starting new game");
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
  g_mgr->onStatusChange = [](const std::string& status) {
    bool bleNow = (status.find("Bluetooth") != std::string::npos);
    bool loraNow = (status.find("LoRa") != std::string::npos);
    
    // Blue flash when Bluetooth comes online
    if (bleNow && !g_bleWasOnline) {
      ledBlueFlash();
    }
    g_bleWasOnline = bleNow;
    
    // Blue flash when LoRa comes online
    if (loraNow && !g_loraWasOnline) {
      ledBlueFlash();
    }
    g_loraWasOnline = loraNow;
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
  g_radioMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(radioTask, "radio", 16384, nullptr, 2, nullptr, 1);

  g_ui.reset(new Ui(*g_eng));
  g_ui->settings.sound = true;
  g_ui->settings.volume = 2;
  g_ui->settings.ledNotifications = true;
  
  // Load persistent UI settings (LED notifications, sound, volume)
  loadUiSettings(g_ui->settings);
  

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

// Update LED based on game state and radio status (using FastLED)
void updateLed(const RadioInfo& ri) {
  static uint32_t lastBlinkMs = 0;
  static bool ledState = false;
  
  uint32_t now = millis();
  
  // If LED notifications are disabled in settings, turn off LED completely
  if (!g_ui->settings.ledNotifications) {
    leds[0] = CRGB::Black;
    FastLED.show();
    return;
  }
  
  // Check for queued LED notifications first
  if (!g_ledQueue.empty()) {
    LedNotification& notif = g_ledQueue.front();
    uint32_t elapsed = now - notif.startMs;
    
    if (elapsed >= notif.durationMs) {
      // Notification complete, remove it and return to steady green
      g_ledQueue.pop_front();
      leds[0] = CRGB::Green;
      FastLED.show();
    } else {
      // Execute the notification pattern with solid colors for visibility
      switch (notif.pattern) {
        case LED_SOLID:
          leds[0] = CRGB(0, 255, 0);  // Green solid
          break;
        case LED_BLINK_FAST:  // Danger: solid red
          leds[0] = CRGB(255, 0, 0);  // Red
          break;
        case LED_BLINK_SLOW:  // Radio active: solid blue
          leds[0] = CRGB(0, 0, 255);  // Blue
          break;
        case LED_DOUBLE_BLINK:  // Milestone: solid yellow
          leds[0] = CRGB(255, 255, 0);  // Yellow
          break;
        case LED_TRIPLE_BLINK:  // Alliance: solid cyan
          leds[0] = CRGB(0, 255, 255);  // Cyan
          break;
      }
      FastLED.show();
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
      leds[0] = ledState ? CRGB(255, 0, 0) : CRGB::Black;
      lastBlinkMs = now;
    }
  } else {
    // Steady green for normal operation
    leds[0] = CRGB::Green;
  }
  FastLED.show();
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
  if (g_radioMutex) {
    if (xSemaphoreTake(g_radioMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      try {
        if (now - g_lastPoll >= 1000) { g_eng->poll(wall); g_lastPoll = now; }
        for (auto& f : g_eng->takeOutbox()) g_mgr->send(f, now);
      } catch (...) {
        // Ignore exceptions in main loop radio handling
      }
      xSemaphoreGive(g_radioMutex);
    }
  }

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
    
    // Trigger LED notifications based on event kind (only if enabled in settings)
    if (g_ui->settings.ledNotifications) {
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
    // Serialize the game state
    std::vector<uint8_t> saveData = g_eng->serialize();
    
    // Try NVS first (works with M5 Launcher)
    bool saved = false;
    if (g_nvsOk) {
      saved = saveGameToNvs(saveData);
    }
    
    // Also save to filesystem if available
    if (g_fsOk) {
      bool fsSaved = g_eng->saveFile(kSavePath);
      if (fsSaved) {
        writeU32(kClockPath, wallSeconds());
        if (!saved) {
          Serial.println("Game saved to filesystem successfully");
          saved = true;
        }
      } else if (!saved) {
        Serial.printf("Failed to save game to %s\n", kSavePath);
      }
    } else if (!saved) {
      Serial.println("Cannot save: filesystem not available");
    }
    
    if (saved) {
      g_ui->toast(EventKind::Info, "Game saved", now);
    } else {
      g_ui->toast(EventKind::Danger, "Save failed", now);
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
  // Handle UI settings save trigger (LED notifications, sound, volume)
  if (g_ui->takeSettingsSaveRequest()) {
    if (saveUiSettings(g_ui->settings)) {
      g_ui->toast(EventKind::Info, "Settings saved", now);
    } else {
      g_ui->toast(EventKind::Danger, "Failed to save settings", now);
    }
  }

  

  
  if (quit) {                                              // there is no "exit" on a microcontroller: save, blank, and sleep until a key
    std::vector<uint8_t> saveData = g_eng->serialize();
    bool saved = false;
    
    if (g_nvsOk) {
      saved = saveGameToNvs(saveData);
    }
    
    if (!saved && g_fsOk) {
      saved = g_eng->saveFile(kSavePath);
      if (saved) {
        writeU32(kClockPath, wallSeconds());
        Serial.println("Game saved on quit to filesystem");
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
    g_ui->render(*g_canvas, now, wall, ri);
    present(*g_canvas);
  }

  if (now - g_lastSave >= 60000) {
    std::vector<uint8_t> saveData = g_eng->serialize();
    bool saved = false;
    
    if (g_nvsOk) {
      saved = saveGameToNvs(saveData);
    }
    
    if (!saved && g_fsOk) {
      saved = g_eng->saveFile(kSavePath);
      if (saved) {
        writeU32(kClockPath, wall);
        Serial.println("Auto-saved game to filesystem");
      } else {
        Serial.printf("Failed to auto-save game to %s\n", kSavePath);
      }
    }
    
    g_lastSave = now;
  }
  delay(50);  // Reduced loop frequency to lower CPU load and improve responsiveness
}
