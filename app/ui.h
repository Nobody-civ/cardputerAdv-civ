// Screens and key handling for the CardputerZero (320x170). Pure logic + drawing into a Canvas:
// no framebuffer, no evdev, no sound here, so it is fully testable on any machine.
#pragma once
#include <deque>
#include <string>
#include "../core/engine.h"
#include "gfx.h"

namespace cz {

enum class Key : uint8_t { None, Left, Right, Up, Down, Enter, Esc, Tab, N1, N2, N3, N4, M, Q, Backspace, R, N, K, V, U, W };
// One key press from any platform: `key` drives navigation, `ch` is the printable character typed (0 if none), used while naming.
struct KeyEvent { Key key = Key::None; char ch = 0; };
enum class UiAction : uint8_t { None, Quit };

struct RadioInfo {
  std::string status = "No radio";   // from RadioManager::status()
  bool lora = false, ble = false;
  uint32_t droppedFrames = 0;
  bool gpsAlive = false;             // any NMEA text received recently
  bool gpsFix = false;
  double lat = 0, lon = 0;
  int sats = 0;
  std::string note;                  // e.g. "LoRa: no unit detected"
  int batteryPct = -1;               // 0-100%, or -1 if unknown
  bool isCharging = false;            // true when device is charging
};

struct UiSettings {
  bool sound = true;
  int volume = 2;                    // 0..3
  bool ledNotifications = true;      // LED notification toggle
  bool batterySaver = false;         // reduced radio activity for battery life
  bool autoUpdate = false;
  std::string wifiSsid;
  std::string wifiPassword;
};

class Ui {
 public:
  explicit Ui(Engine& e) : e_(e) {}
  UiSettings settings;
  int tab = 0;                       // 0 Civ, 1 Peers, 2 Log, 3 Radio, 4 Stats, 5 Settings

  UiAction handleKey(Key k);
  // Text entry (naming). While textMode() is true the platform should send typed characters through handleChar()
  // instead of mapping letters to navigation keys; Enter / Esc / Backspace / Tab still arrive through handleKey().
  void handleChar(char ch);
  bool textMode() const { return mode_ == Mode::Name || mode_ == Mode::Code || mode_ == Mode::Chat ; }
  void promptName(bool newGame, bool mandatory = false);   // open the naming screen. newGame = start over with that name
  bool takeSaveRequest() { bool r = saveReq_; saveReq_ = false; return r; }   // true once after a rename/reset: save now
  bool takeSettingsSaveRequest() { bool r = settingsSaveReq_; settingsSaveReq_ = false; return r; }  // true once after settings change
  void triggerSettingsSave() { settingsSaveReq_ = true; }
  const std::string& nameBuffer() const { return nameBuf_; }
  const std::string& nameSuggestion() const { return suggestion_; }
  bool confirmingReset() const { return mode_ == Mode::ConfirmReset; }
  bool enteringCode() const { return mode_ == Mode::Code; }
  const std::string& codeBuffer() const { return codeBuf_; }
  const std::string& codeMessage() const { return codeMsg_; }
  void toast(EventKind kind, const std::string& text, uint32_t nowMs);   // banner for an alert
  void render(Canvas& c, uint32_t nowMs, uint32_t nowS, const RadioInfo& radio);
  bool confirmingQuit() const { return confirmQuit_; }
  int selectedPeer() const { return peerSel_; }
  int logScroll() const { return logScroll_; }
  
  // Chat
  void promptChat();
  bool enteringChat() const { return mode_ == Mode::Chat; }
  const std::string& chatBuffer() const { return chatBuf_; }
  bool takeChatSendRequest() { bool r = chatSendReq_; chatSendReq_ = false; return r; }
  
  // OTA update
  void triggerOtaUpdate();
  bool takeOtaUpdateRequest() { bool r = otaUpdateReq_; otaUpdateReq_ = false; return r; }
  void showAwaySummary(const std::string& text) { awaySummaryText_ = text; mode_ = Mode::AwaySummary; }
  

  static std::string fmtNum(double v);                 // 1234 -> "1.2k", 2500000 -> "2.5M"
  static std::string fmtAgo(uint32_t seconds);         // "now", "5m", "3h", "2d"
  static std::vector<std::string> wrap(const std::string& s, size_t cols);

 private:
  struct Toast { EventKind kind; std::string text; uint32_t untilMs; };
  void drawHeader(Canvas& c, const RadioInfo& r);
  void drawTabs(Canvas& c, const RadioInfo& r);
  void drawCiv(Canvas& c, uint32_t nowMs);
  void drawPeers(Canvas& c, uint32_t nowS);
  void drawLog(Canvas& c);
  void drawRadio(Canvas& c, const RadioInfo& r);
  void drawStats(Canvas& c, uint32_t nowS);
  void drawSettings(Canvas& c, const RadioInfo& r);
  void drawToast(Canvas& c, uint32_t nowMs);
  void drawQuit(Canvas& c);
  void drawReset(Canvas& c);
  void drawName(Canvas& c, uint32_t nowMs);
  void drawCode(Canvas& c, uint32_t nowMs);
  void drawChat(Canvas& c, uint32_t nowMs);
  void drawAwaySummary(Canvas& c);
  UiAction handleCodeKey(Key k);
  UiAction handleChatKey(Key k);
  void newSuggestion();
  UiAction handleNameKey(Key k);
  void commitName();

  Engine& e_;
  std::deque<Toast> toasts_;
  enum class Mode : uint8_t { Normal, ConfirmReset, Name, Code, Chat, AwaySummary };
  int logTab_ = 0;  // Log page sub-tab: 0=Events, 1=Chronicle, 2=Wonders
  Mode mode_ = Mode::Normal;
  std::string nameBuf_, suggestion_, codeBuf_, codeMsg_, chatBuf_;
  bool codeOk_ = false, chatSendReq_ = false, otaUpdateReq_ = false, settingsSaveReq_ = false;
  uint32_t nowS_ = 0;
  bool nameNewGame_ = false, nameMandatory_ = false, saveReq_ = false;
  std::string awaySummaryText_;  // "While You Were Away" summary
  uint32_t suggestN_ = 0;
  bool confirmQuit_ = false;
  int peerSel_ = 0, logScroll_ = 0;
  int settingsMenuIdx_ = 0;
  int resetConfirmCount_ = 0;
  bool wifiSetting_ = true;  // true=SSID, false=password
};

}  // namespace cz
