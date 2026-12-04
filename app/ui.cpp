#include "ui.h"
#include "scene.h"
#include "../core/wonders.h"
#include <algorithm>
#include <cmath>

namespace cz {

static const uint16_t kKindCol[] = {col::dim, col::gold, col::accent, col::good, col::bad};
static uint16_t kindColor(EventKind k) { return kKindCol[static_cast<int>(k)]; }

std::string Ui::fmtNum(double v) {
  char b[32];
  if (v < 1000) std::snprintf(b, sizeof b, "%d", static_cast<int>(v));
  else if (v < 1e6) std::snprintf(b, sizeof b, "%.1fk", v / 1e3);
  else if (v < 1e9) std::snprintf(b, sizeof b, "%.1fM", v / 1e6);
  else std::snprintf(b, sizeof b, "%.1fB", v / 1e9);
  return b;
}

std::string Ui::fmtAgo(uint32_t s) {
  char b[24];
  if (s < 10) return "now";
  if (s < 90) std::snprintf(b, sizeof b, "%us", s);
  else if (s < 5400) std::snprintf(b, sizeof b, "%um", s / 60);
  else if (s < 172800) std::snprintf(b, sizeof b, "%uh", s / 3600);
  else std::snprintf(b, sizeof b, "%ud", s / 86400);
  return b;
}

std::vector<std::string> Ui::wrap(const std::string& s, size_t cols) {
  std::vector<std::string> out;
  std::string line, word;
  auto flush = [&]() { if (!line.empty()) out.push_back(line); line.clear(); };
  for (size_t i = 0; i <= s.size(); i++) {
    if (i == s.size() || s[i] == ' ') {
      while (word.size() > cols) { flush(); out.push_back(word.substr(0, cols)); word.erase(0, cols); }
      if (!word.empty()) {
        if (!line.empty() && line.size() + 1 + word.size() > cols) flush();
        line += (line.empty() ? "" : " ") + word;
      }
      word.clear();
    } else word += s[i];
  }
  flush();
  return out;
}

// ------------------------------------------------------------------ input
void Ui::newSuggestion() {
  Rng r(e_.civ.id * 2654435761u + e_.civ.tick * 40503u + (++suggestN_) * 0x9E3779B9u);
  suggestion_ = makeName(r);
}

void Ui::promptName(bool newGame, bool mandatory) {
  mode_ = Mode::Name; nameNewGame_ = newGame; nameMandatory_ = mandatory; nameBuf_.clear(); confirmQuit_ = false;
  // For WiFi settings, pre-fill with existing value and don't show random suggestion
  if (tab == 5 && settingsMenuIdx_ == 5) {
    nameBuf_ = settings.wifiSsid;
  } else if (tab == 5 && settingsMenuIdx_ == 6) {
    nameBuf_ = settings.wifiPassword;
  } else {
    newSuggestion();
  }
}

void Ui::commitName() {
  std::string n = cleanName(nameBuf_);
  if (n.empty()) n = suggestion_;
  // Check if we're in WiFi settings mode
  if (tab == 5 && (settingsMenuIdx_ == 5 || settingsMenuIdx_ == 6)) {
    // We're setting WiFi credentials
    if (settingsMenuIdx_ == 5) {
      settings.wifiSsid = nameBuf_.empty() ? n : nameBuf_;
      settingsSaveReq_ = true;
      // Now automatically prompt for password
      settingsMenuIdx_ = 6;
      wifiSetting_ = false;
      nameBuf_.clear();
      suggestion_.clear();
      promptName(false);
      return;
    } else {
      settings.wifiPassword = nameBuf_.empty() ? n : nameBuf_;
      toast(EventKind::Info, "WiFi settings saved", 0);
    }
    settingsSaveReq_ = true;
    mode_ = Mode::Normal; nameBuf_.clear();
    return;
  }
  if (nameNewGame_) e_.resetCivilization(n); else e_.rename(n);
  mode_ = Mode::Normal; nameBuf_.clear(); saveReq_ = true; tab = 0; peerSel_ = 0; logScroll_ = 0;
}

void Ui::handleChar(char ch) {
  if (mode_ == Mode::Chat) {
    // Allow printable ASCII for chat messages
    if (ch >= ' ' && ch <= '~' && chatBuf_.size() < 128) {
      chatBuf_ += ch;
    }
    return;
  }
  if (mode_ == Mode::Code) {
    bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-';
    if (ok && codeBuf_.size() < 64) { codeBuf_ += static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); codeMsg_.clear(); }
    return;
  }
  if (mode_ != Mode::Name) return;
  
  // For WiFi settings, allow longer input and any printable character
  bool isWifiSetting = (tab == 5 && (settingsMenuIdx_ == 5 || settingsMenuIdx_ == 6));
  size_t wifiLimit = 63;
  size_t nameLimit = kMaxNameLen;
  
  if (isWifiSetting) {
    if (nameBuf_.size() >= wifiLimit) return;
    // Allow any printable ASCII for WiFi SSID/password
    if (ch >= ' ' && ch <= '~') {
      nameBuf_ += ch;
      return;
    }
  } else {
    if (nameBuf_.size() >= nameLimit) return;
    bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '\'' || ch == ' ';
    if (!ok) return;
    if (ch == ' ' && (nameBuf_.empty() || nameBuf_.back() == ' ')) return;
    if (ch >= 'a' && ch <= 'z' && (nameBuf_.empty() || nameBuf_.back() == ' ')) ch = static_cast<char>(ch - 32);   // Capitalise words
    nameBuf_ += ch;
  }
}

UiAction Ui::handleNameKey(Key k) {
  // Check if we're in WiFi settings mode
  bool isWifiSetting = (tab == 5 && (settingsMenuIdx_ == 5 || settingsMenuIdx_ == 6));
  
  switch (k) {
    case Key::Enter: commitName(); break;
    case Key::Backspace: if (!nameBuf_.empty()) nameBuf_.pop_back(); break;
    case Key::Tab:
      if (isWifiSetting) {
        // For WiFi settings, Tab just clears the input
        nameBuf_.clear();
      } else {
        nameBuf_.clear(); newSuggestion();
      }
      break;
    case Key::Esc:
      if (nameMandatory_) commitName();                     // first start: Esc just takes the suggested name
      else { mode_ = Mode::Normal; nameBuf_.clear(); }
      break;
    default: break;
  }
  return UiAction::None;
}

UiAction Ui::handleCodeKey(Key k) {
  switch (k) {
    case Key::Enter:
      if (!codeBuf_.empty()) {
        codeOk_ = e_.redeemCode(codeBuf_, nowS_, codeMsg_);
        if (codeOk_) saveReq_ = true;
        codeBuf_.clear();
        mode_ = Mode::Normal;  // Exit code entry after submitting
      }
      break;
    case Key::Backspace:
      if (!codeBuf_.empty()) {
        codeBuf_.pop_back();
      } else {
        // Empty buffer: close the code prompt
        mode_ = Mode::Normal;
        codeMsg_.clear();
      }
      break;
    case Key::Esc:
      mode_ = Mode::Normal;
      codeBuf_.clear();
      codeMsg_.clear();
      break;
    default: break;
  }
  return UiAction::None;
}

UiAction Ui::handleKey(Key k) {
  if (k == Key::None) return UiAction::None;
  if (mode_ == Mode::Name) return handleNameKey(k);
  if (mode_ == Mode::Code) return handleCodeKey(k);
  if (mode_ == Mode::Chat) return handleChatKey(k);
  if (mode_ == Mode::AwaySummary) {
    if (k == Key::Enter) {
      mode_ = Mode::Normal;
      awaySummaryText_.clear();
    }
    return UiAction::None;
  }
  if (mode_ == Mode::ConfirmReset) {
    if (k == Key::Enter) {
      resetConfirmCount_++;
      if (resetConfirmCount_ >= 2) {
        resetConfirmCount_ = 0;
        promptName(true);
      }
    } else {
      resetConfirmCount_ = 0;
      mode_ = Mode::Normal;
    }
    return UiAction::None;
  }
  if (confirmQuit_) {
    if (k == Key::Enter || k == Key::Q) return UiAction::Quit;
    confirmQuit_ = false;                                   // any other key cancels
    return UiAction::None;
  }
  switch (k) {
    case Key::Esc:
      if (mode_ != Mode::Normal) { mode_ = Mode::Normal; } else { tab = 0; }
      break;
    case Key::Backspace: case Key::Q: confirmQuit_ = true; break;
    case Key::N: if (tab == 3) promptName(false); break;

    case Key::K: if (tab == 3) { mode_ = Mode::Code; codeBuf_.clear(); codeMsg_.clear(); } break;
    case Key::V: if (tab == 3) promptChat(); break;

    case Key::W: break;  // WiFi removed
    case Key::M: settings.sound = !settings.sound; settingsSaveReq_ = true; break;
    case Key::Tab: tab = (tab + 1) % 6; break;
    case Key::N1: tab = 0; break;
    case Key::N2: tab = 1; break;
    case Key::N3: tab = 2; break;
    case Key::N4: tab = 3; break;
    case Key::Up:
      if (tab == 1) peerSel_ = std::max(0, peerSel_ - 1);
      else if (tab == 2) logScroll_ = std::max(0, logScroll_ - 1);
      else if (tab == 5) settingsMenuIdx_ = std::max(0, settingsMenuIdx_ - 1);
      break;
    case Key::Down:
      if (tab == 1) peerSel_ = std::min(std::max(0, static_cast<int>(e_.dip.peers.size()) - 1), peerSel_ + 1);
      else if (tab == 2) logScroll_ = std::min(std::max(0, static_cast<int>(e_.log.events.size()) - 1), logScroll_ + 1);
      else if (tab == 5) settingsMenuIdx_ = std::min(7, settingsMenuIdx_ + 1);
      break;
    case Key::Enter:
      if (tab == 2) {
        // Switch Log sub-tab
        logTab_ = (logTab_ + 1) % 3;
      } else if (tab == 5) {
        switch (settingsMenuIdx_) {
          case 0: // Sound toggle
            settings.sound = !settings.sound;
            toast(EventKind::Info, "Sound " + std::string(settings.sound ? "on" : "off"), 0);
            settingsSaveReq_ = true;
            break;
          case 1: // LED Notifications toggle
            settings.ledNotifications = !settings.ledNotifications;
            toast(EventKind::Info, "LED Alerts " + std::string(settings.ledNotifications ? "on" : "off"), 0);
            settingsSaveReq_ = true;
            break;
          case 2: // Battery Saver toggle
            settings.batterySaver = !settings.batterySaver;
            toast(EventKind::Info, "Battery Saver " + std::string(settings.batterySaver ? "on" : "off"), 0);
            settingsSaveReq_ = true;
            break;
          case 3: // Volume (use left/right to adjust)
            break;
          case 5: // Configure WiFi - prompt for SSID first, then password
            settingsMenuIdx_ = 5;  // Reset to SSID step
            wifiSetting_ = true;
            promptName(false);  // Reuse name prompt for WiFi SSID
            break;
          case 8: // Reset Progress
            resetConfirmCount_ = 0;
            mode_ = Mode::ConfirmReset;
            break;
        }
      }
      break;
    case Key::Left:
      if (tab == 5 && settingsMenuIdx_ == 3) {
        settings.volume = std::max(0, settings.volume - 1);
        toast(EventKind::Info, "Volume: " + std::to_string(settings.volume), 0);
        settingsSaveReq_ = true;
      } else {
        tab = (tab + 5) % 6;
      }
      break;
    case Key::Right:
      if (tab == 5 && settingsMenuIdx_ == 3) {
        settings.volume = std::min(3, settings.volume + 1);
        toast(EventKind::Info, "Volume: " + std::to_string(settings.volume), 0);
        settingsSaveReq_ = true;
      } else {
        tab = (tab + 1) % 6;
      }
      break;
    default: break;
  }
  return UiAction::None;
}

void Ui::toast(EventKind kind, const std::string& text, uint32_t nowMs) {
  toasts_.push_back({kind, text, nowMs + 5000});
  if (toasts_.size() > 4) toasts_.pop_front();
}

// ------------------------------------------------------------------ drawing
void Ui::drawHeader(Canvas& c, const RadioInfo& r) {
  c.rect(0, 0, c.w(), 15, col::panel);
  c.hline(0, 15, c.w(), col::line);
  // Left: civ name
  c.text(4, 1, Canvas::fit(e_.civ.name, c.w() / 3 - 6), col::text);
  // Center: battery status with charging indicator
  std::string battStr;
  uint16_t battCol = col::text;
  if (r.batteryPct >= 0) {
    battStr = "Bat:" + std::to_string(r.batteryPct) + "%";
    if (r.isCharging) {
      battStr += " x4";
      battCol = col::good;
    } else if (r.batteryPct <= 20) {
      battCol = col::bad;
    } else if (r.batteryPct <= 50) {
      battCol = col::warn;
    } else {
      battCol = col::good;
    }
  } else {
    battStr = "Bat:?";
    battCol = col::dim;
  }
  c.text(c.w() / 3, 1, battStr, battCol);
  // Right: radio status
  std::string right = r.status;
  uint16_t rc = (r.lora || r.ble) ? col::good : col::bad;
  c.textRight(c.w() - 4, 1, Canvas::fit(right, c.w() / 3 - 6), rc);
}

void Ui::drawTabs(Canvas& c, const RadioInfo&) {
  static const char* names[] = {"Civ", "Peers", "Log", "Radio", "Stats", "Set"};
  int tabCount = 6;
  c.rect(0, c.h() - 14, c.w(), 14, col::panel);
  c.hline(0, c.h() - 14, c.w(), col::line);
  
  // Calculate widths for all tabs
  std::vector<int> tabWidths(tabCount);
  int totalW = 0;
  for (int i = 0; i < tabCount; i++) {
    std::string n = names[i];
    if (i == 1 && !e_.dip.peers.empty()) n += "(" + std::to_string(e_.dip.peers.size()) + ")";
    tabWidths[i] = c.textWidth(n) + 8;
    totalW += tabWidths[i] + 2;
  }
  totalW -= 2;  // Remove trailing gap
  
  // If tabs fit, center them; otherwise scroll to show current tab
  int x = (c.w() - totalW) / 2;
  if (x < 0) {
    // Tabs don't fit - scroll so current tab is visible
    int currentX = 0;
    for (int i = 0; i < tab && i < tabCount; i++) {
      currentX += tabWidths[i] + 2;
    }
    x = -(currentX - 1);
    // Don't scroll past the end
    int maxX = c.w() - totalW;
    if (x > maxX) x = maxX;
  }
  
  for (int i = 0; i < tabCount; i++) {
    std::string n = names[i];
    if (i == 1 && !e_.dip.peers.empty()) n += "(" + std::to_string(e_.dip.peers.size()) + ")";
    int w = tabWidths[i];
    // Only draw tabs that are visible on screen
    if (x + w > 0 && x < c.w()) {
      if (i == tab) c.rect(x - 2, c.h() - 13, w, 13, col::line);
      c.text(x + 1, c.h() - 13, n, i == tab ? col::accent : col::dim);
    }
    x += w + 2;
  }
}

void Ui::drawCiv(Canvas& c, uint32_t nowMs) {
  const Civilization& v = e_.civ;
  const bool tight = c.h() < 150;
  const int st = tight ? 11 : 13;
  const int top = 17, bottom = c.h() - 15;                 // between header and tab bar
  // Calculate active effects count for layout
  int effectLines = 0;
  if (e_.goldenLeft > 0) effectLines++;
  if (e_.dip.dreadUntilS > nowS_) effectLines++;
  if (e_.fx.id != 0 && e_.fx.untilS > nowS_) effectLines++;
  int effectSpace = effectLines > 0 ? effectLines * 10 + 4 : 0;
  const int stats = st * 4 + 2;                            // techs, pop, resources, research
  const int eraRow = tight ? st : 20;
  int y = top;
  char b[64];
  int yr = v.year();
  std::snprintf(b, sizeof b, yr < 0 ? "%d BC" : "%d AD", yr < 0 ? -yr : yr);
  const bool sealed = e_.sealedEra.active, collective = e_.member && !sealed;
  const std::string eraLabel = sealed ? e_.sealedEra.name : collective ? "Part of the Singularity" : eraName(v.eraIdx());
  if (sealed) std::snprintf(b, sizeof b, "%s", e_.sealedEra.year.c_str());
  else if (collective) std::snprintf(b, sizeof b, "Beyond Time");
  if (tight) c.text(6, y, eraLabel, sealed || collective ? col::gold : col::accent);
  else c.text(6, y - 1, eraLabel, sealed || collective ? col::gold : col::accent, Font::Big);
  c.textRight(c.w() - 6, y + (tight ? 0 : 3), b, col::dim);
  y += eraRow;
  // the living scene fills whatever height is left
  int sceneH = std::min(64, bottom - y - stats - effectSpace);
  if (sceneH >= 30) { if (sealed) drawScript(c, 4, y, c.w() - 8, sceneH, e_.sealedEra.script, nowMs); else if (collective) drawScript(c, 4, y, c.w() - 8, sceneH, collectiveScript(), nowMs); else drawScene(c, 4, y, c.w() - 8, sceneH, v.eraIdx(), nowMs, v.id, v.pop()); c.frame(3, y - 1, c.w() - 6, sceneH + 2, col::line); y += sceneH + 3; }
  const int bx = 78;
  int known = v.techsKnown();
  std::snprintf(b, sizeof b, "Techs %d/%d", known, TECH_COUNT);
  c.text(6, y, b, col::text);
  c.bar(bx + 22, y + 4, c.w() - bx - 22 - 6, 6, static_cast<float>(known) / TECH_COUNT, col::accent);
  y += st;
  std::snprintf(b, sizeof b, "Pop %s", fmtNum(v.popf).c_str());
  c.text(6, y, b, col::text);
  std::string flag = v.atThreshold ? "SINGULARITY!" : v.starving ? "STARVING" : v.droughtLeft ? "drought" : v.personalityLabel();
  uint16_t fc = v.atThreshold ? col::gold : v.starving ? col::bad : v.droughtLeft ? col::warn : col::dim;
  c.textRight(c.w() - 6, y, flag, fc);
  int popBar = c.w() - bx - 22 - 6 - c.textWidth(flag) - 8;
  c.bar(bx + 22, y + 4, std::max(20, popBar), 6, v.popf / std::max(1.f, v.popCap()), v.starving ? col::bad : col::good);
  y += st;
  static const uint16_t rc[] = {col::food, col::wood, col::stone, col::metal, col::know};
  static const char* rnames[] = {"Fod", "Wod", "Stn", "Met", "Kno"};
  const int cell = (c.w() - 8) / RES_COUNT;
  for (int r = 0; r < RES_COUNT; r++) {
    std::string t = std::string(rnames[r]) + " " + fmtNum(v.res[r]);
    c.text(4 + r * cell, y, t, rc[r]);
  }
  y += st;
  // Show active effects (Golden Age, Dread, Sky events)
  std::vector<std::pair<std::string, uint16_t>> effects;
  if (e_.goldenLeft > 0) effects.push_back({"Golden Age", col::gold});
  if (e_.dip.dreadUntilS > nowS_) effects.push_back({"Red Dawn", col::bad});
  if (e_.fx.id != 0 && e_.fx.untilS > nowS_) {
    const char* fxName = e_.fx.id == 1 ? "Meteor Shower" : e_.fx.id == 2 ? "Eclipse" : e_.fx.id == 3 ? "Aurora" : "Comet";
    effects.push_back({std::string(fxName), col::accent});
  }
  if (!effects.empty()) {
    y += 2;
    for (const auto& eff : effects) {
      c.text(6, y, "* " + eff.first, eff.second);
      y += 10;
    }
    y += 2;
  }
  
  std::string research = sealed ? (e_.sealedEra.lines.size() > 2 ? e_.sealedEra.lines[2] : std::string()) : collective ? std::string("You are one with the whole.") : v.targetTech >= 0 ? std::string("Researching ") + techDef(v.targetTech).name : "Choosing next goal...";
  c.text(6, y, Canvas::fit(research, c.w() - 12), col::gold);
}

void Ui::drawPeers(Canvas& c, uint32_t nowS) {
  const auto& peers = e_.dip.peers;
  if (peers.empty()) {
    c.text(10, 40, "No other civilizations met yet.", col::dim);
    c.text(10, 56, "Stay within radio range of another", col::dim);
    c.text(10, 69, "CardputerZero running this app.", col::dim);
    return;
  }
  int sel = std::min(peerSel_, static_cast<int>(peers.size()) - 1);
  const bool tight = c.h() < 150;
  const int rows = (c.h() - 32) / 13, listW = c.w() * 150 / 320;
  int first = std::max(0, std::min(sel - rows / 2, static_cast<int>(peers.size()) - rows));
  for (int i = 0; i < rows && first + i < static_cast<int>(peers.size()); i++) {
    const Peer& p = peers[first + i];
    int y = 18 + i * 13;
    bool on = first + i == sel;
    if (on) c.rect(0, y - 1, listW, 13, col::line);
    bool near = e_.dip.inRange(p, nowS);
    c.rect(4, y + 4, 5, 5, near ? col::good : col::dim);
    c.text(13, y, Canvas::fit(p.name, listW - 30), p.allied ? col::good : col::text);
    if (p.allied) c.textRight(listW - 3, y, "A", col::good);
  }
  c.rect(listW, 17, 1, c.h() - 32, col::line);
  const Peer& p = peers[sel];
  int x = listW + 8, y = 19;
  c.text(x, y, Canvas::fit(p.name, c.w() - x - 4), col::text); y += tight ? 12 : 15;
  c.text(x, y, Canvas::fit(eraName(p.era), c.w() - x - 4), col::accent); y += tight ? 12 : 14;
  char b[64];
  const std::pair<const char*, std::string> rowsv[] = {
    {"Pop", fmtNum(p.pop)}, {"Attack", fmtNum(p.atk)}, {"Defense", fmtNum(p.def)},
    {"Met", std::to_string(p.encounters) + "x"},
    {"Heard", e_.dip.inRange(p, nowS) ? std::string("in range") : fmtAgo(nowS - std::min(nowS, p.lastHeardS)) + " ago"},
  };
  for (auto& r : rowsv) { c.text(x, y, r.first, col::dim); c.textRight(c.w() - 6, y, r.second, col::text); y += tight ? 11 : 12; }
  std::snprintf(b, sizeof b, "Relation %+d", p.relation);
  c.text(x, y, b, p.relation > 20 ? col::good : p.relation < -20 ? col::bad : col::dim);
  if (tight) {
    if (p.allied) c.textRight(c.w() - 6, y, "ALLY", col::good);
    else if (p.relation < -50) c.textRight(c.w() - 6, y, "hostile", col::bad);
    return;
  }
  y += 13;
  if (p.allied) c.text(x, y, "ALLIED", col::good);
  else if (p.relation < -50) c.text(x, y, "hostile", col::bad);
}

void Ui::drawLog(Canvas& c) {
  // Draw tab strip
  const int tabW = c.w() / 3;
  const char* tabNames[] = {"Events", "Chronicle", "Wonders"};
  for (int i = 0; i < 3; i++) {
    uint16_t bg = (i == logTab_) ? col::accent : col::panel;
    uint16_t fg = (i == logTab_) ? col::bg : col::dim;
    c.rect(i * tabW, 18, tabW - 1, 14, bg);
    c.text(i * tabW + 4, 19, tabNames[i], fg);
  }
  
  int y = 36;
  const int bottom = c.h() - 16;
  
  if (logTab_ == 0) {
    // Events tab - show recent events
    const auto& ev = e_.log.events;
    if (ev.empty()) {
      c.text(10, 50, "No events yet.", col::dim);
      return;
    }
    int showCount = std::min((int)ev.size(), 5);
    for (int i = showCount - 1; i >= 0 && y < bottom - 8; i--) {
      try {
        const Event& e = ev[ev.size() - showCount + i];
        std::string prefix = e.whileAway ? "~ " : "";
        std::string text = e.text;
        if (text.size() > 80) text = text.substr(0, 80) + "...";
        bool hasContent = false;
        for (auto& ch : text) {
          if (ch == '\0' || ch < ' ' || ch > '~') ch = ' ';
          if (ch != ' ') hasContent = true;
        }
        if (!hasContent) text = "(no details)";
        size_t cols = (c.w() - 20) / 6;
        if (cols < 10) cols = 10;
        auto lines = wrap(prefix + text, cols);
        for (size_t li = 0; li < lines.size() && y < bottom - 8; li++) {
          if (li == 0) c.rect(3, y + 3, 4, 7, kindColor(e.kind));
          c.text(11, y, lines[li], e.kind == EventKind::Info ? col::dim : col::text);
          y += 12;
        }
        y += 1;
      } catch (...) {
        c.text(6, y, "[corrupted]", col::bad);
        y += 12;
      }
    }
  } else if (logTab_ == 1) {
    // Chronicle tab - show great moments
    const auto& chrono = e_.chronicle;
    if (chrono.empty()) {
      c.text(10, 50, "No chronicle entries yet.", col::dim);
      return;
    }
    int chronoCount = static_cast<int>(chrono.size());
    int start = std::max(0, chronoCount - 3 - logScroll_);
    int end = std::min(start + 3, chronoCount);
    for (int i = start; i < end && y < bottom - 20; i++) {
      try {
        const Engine::ChronEntry& ce = chrono[i];
        std::string text = ce.text;
        if (text.size() > 100) text = text.substr(0, 100) + "...";
        for (auto& ch : text) {
          if (ch == '\0' || ch < ' ' || ch > '~') ch = ' ';
        }
        char yearBuf[16];
        int year = ce.year;
        std::snprintf(yearBuf, sizeof yearBuf, year < 0 ? "%d BC" : "%d AD", year < 0 ? -year : year);
        std::string entryText(yearBuf);
        entryText += " - ";
        entryText += text;
        size_t cols = static_cast<size_t>((c.w() - 20) / 6);
        if (cols < 10) cols = 10;
        auto lines = wrap(entryText, cols);
        for (size_t li = 0; li < lines.size() && y < bottom - 8; li++) {
          if (li == 0) c.rect(3, y + 3, 4, 7, col::gold);
          c.text(11, y, lines[li], col::text);
          y += 12;
        }
        y += 1;
      } catch (...) {
        c.text(6, y, "[corrupted]", col::bad);
        y += 12;
      }
    }
  } else if (logTab_ == 2) {
    // Wonders tab - show built wonders
    int y2 = y;
    c.text(6, y2, "Wonders built:", col::gold);
    y2 += 12;
    bool anyBuilt = false;
    for (int i = 0; i < 8 && y2 < bottom - 8; i++) {
      if (e_.wonders & (1 << i)) {
        const char* name = wonderDef(i).name;
        c.text(6, y2, "* ", col::gold);
        c.text(14, y2, name, col::text);
        anyBuilt = true;
        y2 += 12;
      }
    }
    if (!anyBuilt) {
      c.text(6, y2, "No wonders built yet.", col::dim);
    }
  }
}

void Ui::drawRadio(Canvas& c, const RadioInfo& r) {
  const bool tight = c.h() < 150;
  const int st = tight ? 11 : 13;
  int y = tight ? 18 : 20;
  auto row = [&](const char* k, const std::string& v, uint16_t vc) { c.text(8, y, k, col::dim); c.text(110, y, Canvas::fit(v, c.w() - 116), vc); y += st; };
  row("Radio", r.status, (r.lora || r.ble) ? col::good : col::bad);
  row("LoRa", r.lora ? "active" : "not available", r.lora ? col::good : col::dim);
  row("Bluetooth", r.ble ? "active" : "not available", r.ble ? col::good : col::dim);
  row("Dropped", std::to_string(r.droppedFrames) + " frames", col::text);
  char b[80];
  if (r.gpsFix) { std::snprintf(b, sizeof b, "%.4f, %.4f (%d sats)", r.lat, r.lon, r.sats); row("GPS", b, col::good); }
  else if (r.gpsAlive) { std::snprintf(b, sizeof b, "searching, %d sats", r.sats); row("GPS", b, col::warn); }
  else row("GPS", "no data", col::dim);
  row("Sound", settings.sound ? std::string("on, volume ") + std::to_string(settings.volume) : "muted", settings.sound ? col::text : col::dim);
  if (e_.upd.version) row("Balance pack", "v" + std::to_string(e_.upd.version), col::text);
  if (!r.note.empty()) { y += 2; size_t n = 0; for (auto& l : wrap(r.note, (c.w() - 16) / 6)) { if (tight && n++ >= 1) break; c.text(8, y, l, col::warn); y += 12; } }
  if (tight) c.text(6, c.h() - 27, "N name K code V chat M mute", col::dim);
  else {
    c.text(8, c.h() - 42, "N rename   K enter code", col::dim);
    c.text(8, c.h() - 28, "V chat     M mute   F/X volume", col::dim);
  }
}

void Ui::drawToast(Canvas& c, uint32_t nowMs) {
  while (!toasts_.empty() && nowMs > toasts_.front().untilMs) toasts_.pop_front();
  if (toasts_.empty()) return;
  const Toast& t = toasts_.back();
  uint16_t k = kindColor(t.kind);
  auto lines = wrap(t.text, (c.w() - 20) / 6);
  int h = 6 + 12 * static_cast<int>(std::min<size_t>(lines.size(), 3));
  c.rect(4, 19, c.w() - 8, h, col::panel);
  c.frame(4, 19, c.w() - 8, h, k);
  for (size_t i = 0; i < lines.size() && i < 3; i++) c.text(9, 22 + 12 * static_cast<int>(i), lines[i], col::text);
}

void Ui::drawReset(Canvas& c) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 16;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::bad);
  
  if (resetConfirmCount_ == 0) {
    c.text(x, y0 + 6, "Reset civilization?", col::text, Font::Big);
    c.text(x, y0 + 32, "All progress and peers are lost.", col::dim);
    c.text(x, y0 + 45, "Press Enter to confirm.", col::warn);
  } else {
    c.text(x, y0 + 6, "Are you REALLY sure?", col::text, Font::Big);
    c.text(x, y0 + 32, "This cannot be undone!", col::dim);
    c.text(x, y0 + 45, "Press Enter again to reset.", col::bad);
  }
  c.text(x, y0 + 64, "Any other key = cancel", col::warn);
}

void Ui::drawName(Canvas& c, uint32_t nowMs) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 12, bw = c.w() - 2 * m - 24;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::accent);
  
  // Determine prompt text based on context
  std::string prompt = nameNewGame_ ? "Name your people" : "Rename your people";
  if (tab == 5 && settingsMenuIdx_ == 5) {
    prompt = "Enter WiFi SSID";
  } else if (tab == 5 && settingsMenuIdx_ == 6) {
    prompt = "Enter WiFi Password";
  }
  
  c.text(x, y0 + 6, prompt, col::text, Font::Big);
  c.rect(x, y0 + 30, bw, 16, col::bg);
  c.frame(x, y0 + 30, bw, 16, col::line);
  if (nameBuf_.empty()) c.text(x + 4, y0 + 32, suggestion_, col::dim);
  else c.text(x + 4, y0 + 32, nameBuf_, col::text);
  if ((nowMs / 500) % 2 == 0) c.rect(x + 4 + c.textWidth(nameBuf_), y0 + 33, 1, 11, col::accent);
  c.text(x, y0 + 50, "Enter = OK    Tab = random name", col::warn);
  c.text(x, y0 + 63, nameMandatory_ ? "Type a name, or just press Enter" : "Esc = cancel", col::dim);
}

void Ui::drawCode(Canvas& c, uint32_t nowMs) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 12, bw = c.w() - 2 * m - 24;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::gold);
  c.text(x, y0 + 6, "Enter a code", col::text, Font::Big);
  c.rect(x, y0 + 30, bw, 16, col::bg);
  c.frame(x, y0 + 30, bw, 16, col::line);
  const int maxc = (bw - 8) / 6;
  std::string shown = codeBuf_.size() > static_cast<size_t>(maxc) ? ".." + codeBuf_.substr(codeBuf_.size() - (maxc - 2)) : codeBuf_;
  c.text(x + 4, y0 + 32, shown, col::text);
  if ((nowMs / 500) % 2 == 0) c.rect(x + 4 + c.textWidth(shown), y0 + 33, 1, 11, col::accent);
  if (!codeMsg_.empty()) c.text(x, y0 + 50, Canvas::fit(codeMsg_, bw), codeOk_ ? col::good : col::bad);
  else c.text(x, y0 + 50, "Type your code, then Enter", col::dim);
  c.text(x, y0 + 63, "Esc = close", col::dim);
}

void Ui::promptChat() {
  mode_ = Mode::Chat;
  chatBuf_.clear();
}

UiAction Ui::handleChatKey(Key k) {
  switch (k) {
    case Key::Enter:
      if (!chatBuf_.empty()) {
        chatSendReq_ = true;
        mode_ = Mode::Normal;
      }
      break;
    case Key::Esc: case Key::Backspace:
      if (k == Key::Backspace && !chatBuf_.empty()) chatBuf_.pop_back();
      else mode_ = Mode::Normal;
      break;
  }
  return UiAction::None;
}

void Ui::drawChat(Canvas& c, uint32_t nowMs) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 12, bw = c.w() - 2 * m - 24;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::accent);
  c.text(x, y0 + 6, "Send chat message", col::text, Font::Big);
  c.rect(x, y0 + 30, bw, 16, col::bg);
  c.frame(x, y0 + 30, bw, 16, col::line);
  const int maxc = (bw - 8) / 6;
  std::string shown = chatBuf_.size() > static_cast<size_t>(maxc) ? ".." + chatBuf_.substr(chatBuf_.size() - (maxc - 2)) : chatBuf_;
  c.text(x + 4, y0 + 32, shown, col::text);
  if ((nowMs / 500) % 2 == 0) c.rect(x + 4 + c.textWidth(shown), y0 + 33, 1, 11, col::accent);
  c.text(x, y0 + 50, "Broadcast to nearby civilizations", col::dim);
  c.text(x, y0 + 63, "Enter = send    Esc = cancel", col::warn);
}

void Ui::drawQuit(Canvas& c) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 16;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::warn);
  c.text(x, y0 + 6, "Quit Civilization?", col::text, Font::Big);
  c.text(x, y0 + 32, "Your people keep their progress,", col::dim);
  c.text(x, y0 + 45, "but meet no one while closed.", col::dim);
  c.text(x, y0 + 64, "Enter = quit    other key = stay", col::warn);
}

void Ui::drawAwaySummary(Canvas& c) {
  const int m = c.w() >= 300 ? 30 : 6;
  const int y0 = (c.h() - 140) / 2;
  const int x = m + 16;
  const int bw = c.w() - 2 * m - 32;
  c.rect(m, y0, c.w() - 2 * m, 140, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 140, col::accent);
  c.text(x, y0 + 6, "While You Were Away", col::text, Font::Big);
  std::vector<std::string> wrapped = wrap(awaySummaryText_, bw / 6);
  int ty = y0 + 30;
  for (const auto& line : wrapped) {
    if (ty >= y0 + 110) break;
    c.text(x, ty, line, col::dim);
    ty += 13;
  }
  c.text(x, y0 + 122, "Press Enter to continue", col::warn);
}

void Ui::drawStats(Canvas& c, uint32_t nowS) {
  const bool tight = c.h() < 150;
  const int st = tight ? 11 : 13;
  
  auto row = [&](const char* k, const std::string& v, uint16_t vc) {
    static int y = 20;
    c.text(8, y, k, col::dim);
    c.text(110, y, Canvas::fit(v, c.w() - 116), vc);
    y += st;
  };
  
  // Reset y position
  int y = 20;
  auto rowReset = [&](const char* k, const std::string& v, uint16_t vc) {
    c.text(8, y, k, col::dim);
    c.text(110, y, Canvas::fit(v, c.w() - 116), vc);
    y += st;
  };
  
  rowReset("Population", fmtNum(e_.civ.popf), col::text);
  rowReset("Era", eraName(e_.civ.eraIdx()), col::accent);
  rowReset("Techs known", std::to_string(e_.civ.techsKnown()), col::good);
  rowReset("Year", e_.civ.year() < 0 ? std::to_string(-e_.civ.year()) + " BC" : std::to_string(e_.civ.year()) + " AD", col::text);
  
  // Calculate playtime from tick count (60 seconds per tick)
  uint32_t playSeconds = e_.civ.tick * 60;
  char timeBuf[32];
  if (playSeconds >= 86400) {
    std::snprintf(timeBuf, sizeof timeBuf, "%d days", playSeconds / 86400);
  } else if (playSeconds >= 3600) {
    std::snprintf(timeBuf, sizeof timeBuf, "%d hours", playSeconds / 3600);
  } else {
    std::snprintf(timeBuf, sizeof timeBuf, "%d minutes", playSeconds / 60);
  }
  rowReset("Playtime", timeBuf, col::text);
  
  // Peers met
  rowReset("Peers met", std::to_string(e_.dip.peers.size()), e_.dip.peers.empty() ? col::dim : col::good);
  
  // Alliances
  int alliances = 0;
  for (const auto& p : e_.dip.peers) {
    if (p.allied) alliances++;
  }
  rowReset("Alliances", std::to_string(alliances), alliances > 0 ? col::good : col::dim);
  
  // Resources
  float totalRes = 0;
  for (int i = 0; i < RES_COUNT; i++) totalRes += e_.civ.res[i];
  rowReset("Total resources", fmtNum(totalRes), col::text);
  
  // Wonders (count bits set)
  int wonderCount = 0;
  for (int i = 0; i < 8; i++) {
    if (e_.wonders & (1 << i)) wonderCount++;
  }
  rowReset("Wonders built", std::to_string(wonderCount), wonderCount > 0 ? col::gold : col::dim);
  
  // Milestones (count bits set)
  int milestoneCount = 0;
  for (int i = 0; i < e_.kMilestoneCount; i++) {
    if (e_.milestones & (1 << i)) milestoneCount++;
  }
  rowReset("Milestones", std::to_string(milestoneCount) + "/" + std::to_string(e_.kMilestoneCount), milestoneCount > 0 ? col::good : col::dim);
}

void Ui::drawSettings(Canvas& c, const RadioInfo& ri) {
  const bool tight = c.h() < 150;
  const int st = tight ? 10 : 12;
  
  int y = 20;
  auto row = [&](int idx, const char* k, const std::string& v, uint16_t vc) {
    // Draw selection indicator - arrows only, no bar
    if (idx == settingsMenuIdx_) {
      c.text(4, y, ">", col::good);
      c.text(c.w() - 10, y, "<", col::good);
    }
    uint16_t kc = idx == settingsMenuIdx_ ? col::text : col::dim;
    uint16_t vc2 = idx == settingsMenuIdx_ ? rgb(255, 255, 255) : vc;
    c.text(8, y, k, kc);
    c.text(100, y, Canvas::fit(v, c.w() - 106), vc2);
    y += st;
  };
  
  row(0, "Sound", settings.sound ? "On" : "Off", settings.sound ? col::good : col::dim);
  row(1, "LED Alerts", settings.ledNotifications ? "On" : "Off", settings.ledNotifications ? col::good : col::dim);
  row(2, "Battery Saver", settings.batterySaver ? "On" : "Off", settings.batterySaver ? col::good : col::dim);
  row(3, "Volume", std::to_string(settings.volume) + " / 3", col::text);
  
  // Charging status indicator
  std::string chargeStr = "Charging: " + std::string(ri.isCharging ? "Yes (x4)" : "No");
  uint16_t chargeCol = ri.isCharging ? col::good : col::dim;
  row(4, "Status", chargeStr, chargeCol);
  
  // WiFi settings - single configure button
  std::string wifiStr = settings.wifiSsid.empty() ? "(not configured)" : settings.wifiSsid;
  row(5, "Configure WiFi", wifiStr, settings.wifiSsid.empty() ? col::dim : col::text);
  
#ifdef FIRMWARE_VERSION
  row(6, "Version", FIRMWARE_VERSION, col::text);
#else
  row(6, "Version", "unknown", col::dim);
#endif
  
  // Reset Progress option
  row(7, "Reset Progress", "Confirm to reset", col::warn);
  
  y += 3;
  c.text(8, y, "Up/Dn=Navigate Enter=Toggle Esc=Back", col::dim);
}

void Ui::render(Canvas& c, uint32_t nowMs, uint32_t nowS, const RadioInfo& radio) {
  nowS_ = nowS;
  c.clear();
  switch (tab) {
    case 0: drawCiv(c, nowMs); break;
    case 1: drawPeers(c, nowS); break;
    case 2: drawLog(c); break;
    case 3: drawRadio(c, radio); break;
    case 4: drawStats(c, nowS); break;
    case 5: drawSettings(c, radio); break;
    default: drawCiv(c, nowMs); break;
  }
  drawHeader(c, radio);
  drawTabs(c, radio);
  drawToast(c, nowMs);
  if (mode_ == Mode::ConfirmReset) drawReset(c);
  if (mode_ == Mode::Name) drawName(c, nowMs);
  if (mode_ == Mode::Code) drawCode(c, nowMs);
  if (mode_ == Mode::Chat) drawChat(c, nowMs);
  if (mode_ == Mode::AwaySummary) drawAwaySummary(c);
  if (confirmQuit_) drawQuit(c);
}

}  // namespace cz
