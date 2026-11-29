#include "ui.h"
#include "scene.h"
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
  newSuggestion();
}

void Ui::commitName() {
  std::string n = cleanName(nameBuf_);
  if (n.empty()) n = suggestion_;
  if (nameNewGame_) e_.resetCivilization(n); else e_.rename(n);
  mode_ = Mode::Normal; nameBuf_.clear(); saveReq_ = true; tab = 0; peerSel_ = 0; logScroll_ = 0;
}

void Ui::handleChar(char ch) {
  if (mode_ == Mode::Code) {
    bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-';
    if (ok && codeBuf_.size() < 64) { codeBuf_ += static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); codeMsg_.clear(); }
    return;
  }
  if (mode_ != Mode::Name || nameBuf_.size() >= kMaxNameLen) return;
  bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '\'' || ch == ' ';
  if (!ok) return;
  if (ch == ' ' && (nameBuf_.empty() || nameBuf_.back() == ' ')) return;
  if (ch >= 'a' && ch <= 'z' && (nameBuf_.empty() || nameBuf_.back() == ' ')) ch = static_cast<char>(ch - 32);   // Capitalise words
  nameBuf_ += ch;
}

UiAction Ui::handleNameKey(Key k) {
  switch (k) {
    case Key::Enter: commitName(); break;
    case Key::Backspace: if (!nameBuf_.empty()) nameBuf_.pop_back(); break;
    case Key::Tab: nameBuf_.clear(); newSuggestion(); break;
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
      if (!codeBuf_.empty()) { codeOk_ = e_.redeemCode(codeBuf_, nowS_, codeMsg_); if (codeOk_) saveReq_ = true; codeBuf_.clear(); }
      break;
    case Key::Backspace: if (!codeBuf_.empty()) codeBuf_.pop_back(); break;
    case Key::Esc: mode_ = Mode::Normal; codeBuf_.clear(); codeMsg_.clear(); break;
    default: break;
  }
  return UiAction::None;
}

UiAction Ui::handleKey(Key k) {
  if (k == Key::None) return UiAction::None;
  if (mode_ == Mode::Name) return handleNameKey(k);
  if (mode_ == Mode::Code) return handleCodeKey(k);
  if (mode_ == Mode::ConfirmReset) {
    if (k == Key::Enter) promptName(true); else mode_ = Mode::Normal;
    return UiAction::None;
  }
  if (confirmQuit_) {
    if (k == Key::Enter || k == Key::Q) return UiAction::Quit;
    confirmQuit_ = false;                                   // any other key cancels
    return UiAction::None;
  }
  switch (k) {
    case Key::Esc: case Key::Backspace: case Key::Q: confirmQuit_ = true; break;
    case Key::N: if (tab == 3) promptName(false); break;
    case Key::R: if (tab == 3) mode_ = Mode::ConfirmReset; break;
    case Key::K: if (tab == 3) { mode_ = Mode::Code; codeBuf_.clear(); codeMsg_.clear(); } break;
    case Key::Left: tab = (tab + 3) % 4; break;
    case Key::Right: case Key::Tab: tab = (tab + 1) % 4; break;
    case Key::N1: tab = 0; break;
    case Key::N2: tab = 1; break;
    case Key::N3: tab = 2; break;
    case Key::N4: tab = 3; break;
    case Key::M: settings.sound = !settings.sound; break;
    case Key::Up:
      if (tab == 1) peerSel_ = std::max(0, peerSel_ - 1);
      else if (tab == 2) logScroll_ = std::max(0, logScroll_ - 1);
      else if (tab == 3) settings.volume = std::min(3, settings.volume + 1);
      break;
    case Key::Down:
      if (tab == 1) peerSel_ = std::min(std::max(0, static_cast<int>(e_.dip.peers.size()) - 1), peerSel_ + 1);
      else if (tab == 2) logScroll_ = std::min(std::max(0, static_cast<int>(e_.log.events.size()) - 1), logScroll_ + 1);
      else if (tab == 3) settings.volume = std::max(0, settings.volume - 1);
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
  // Center: battery status
  std::string battStr;
  uint16_t battCol = col::text;
  if (r.batteryPct >= 0) {
    battStr = "Bat:" + std::to_string(r.batteryPct) + "%";
    if (r.batteryPct <= 20) battCol = col::bad;
    else if (r.batteryPct <= 50) battCol = col::warn;
    else battCol = col::good;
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
  static const char* names[] = {"1 Civ", "2 Peers", "3 Log", "4 Radio"};
  c.rect(0, c.h() - 14, c.w(), 14, col::panel);
  c.hline(0, c.h() - 14, c.w(), col::line);
  int x = 4;
  for (int i = 0; i < 4; i++) {
    std::string n = names[i];
    if (i == 1 && !e_.dip.peers.empty()) n += "(" + std::to_string(e_.dip.peers.size()) + ")";
    int w = c.textWidth(n) + 10;
    if (i == tab) c.rect(x - 3, c.h() - 13, w, 13, col::line);
    c.text(x + 2, c.h() - 13, n, i == tab ? col::accent : col::dim);
    x += w + 4;
  }
}

void Ui::drawCiv(Canvas& c, uint32_t nowMs) {
  const Civilization& v = e_.civ;
  const bool tight = c.h() < 150;
  const int st = tight ? 11 : 13;
  const int top = 17, bottom = c.h() - 15;                 // between header and tab bar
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
  int sceneH = std::min(64, bottom - y - stats);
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
  const int cell = (c.w() - 8) / RES_COUNT;
  for (int r = 0; r < RES_COUNT; r++) {
    std::string t = std::string(1, resName(r)[0]) + fmtNum(v.res[r]);
    c.text(4 + r * cell, y, t, rc[r]);
  }
  y += st;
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
  const auto& ev = e_.log.events;
  if (ev.empty()) { c.text(10, 40, "Nothing has happened yet.", col::dim); return; }
  int y = 18;
  int idx = static_cast<int>(ev.size()) - 1 - logScroll_;
  const int bottom = c.h() - 16;
  while (idx >= 0 && y < bottom) {
    const Event& e = ev[idx--];
    std::string prefix = e.whileAway ? "~ " : "";
    auto lines = wrap(prefix + e.text, (c.w() - 20) / 6);
    for (size_t i = 0; i < lines.size() && y < bottom - 8; i++) {
      if (i == 0) c.rect(3, y + 3, 4, 7, kindColor(e.kind));
      c.text(11, y, lines[i], e.kind == EventKind::Info ? col::dim : col::text);
      y += 12;
    }
    y += 1;
  }
  if (logScroll_ > 0) c.textRight(c.w() - 4, 18, "^ newer", col::dim);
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
  if (tight) c.text(6, c.h() - 27, "N name R reset K code M mute Esc quit", col::dim);
  else {
    c.text(8, c.h() - 42, "N rename   R reset   K enter code", col::dim);
    c.text(8, c.h() - 28, "M mute   F/X volume   Esc quit", col::dim);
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
  c.text(x, y0 + 6, "Reset civilization?", col::text, Font::Big);
  c.text(x, y0 + 32, "All progress and peers are lost.", col::dim);
  c.text(x, y0 + 45, "You name the new people next.", col::dim);
  c.text(x, y0 + 64, "Enter = continue  other = cancel", col::warn);
}

void Ui::drawName(Canvas& c, uint32_t nowMs) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 12, bw = c.w() - 2 * m - 24;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::accent);
  c.text(x, y0 + 6, nameNewGame_ ? "Name your people" : "Rename your people", col::text, Font::Big);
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

void Ui::drawQuit(Canvas& c) {
  const int m = c.w() >= 300 ? 30 : 6, y0 = (c.h() - 82) / 2, x = m + 16;
  c.rect(m, y0, c.w() - 2 * m, 82, col::panel);
  c.frame(m, y0, c.w() - 2 * m, 82, col::warn);
  c.text(x, y0 + 6, "Quit Civilization?", col::text, Font::Big);
  c.text(x, y0 + 32, "Your people keep their progress,", col::dim);
  c.text(x, y0 + 45, "but meet no one while closed.", col::dim);
  c.text(x, y0 + 64, "Enter = quit    other key = stay", col::warn);
}

void Ui::render(Canvas& c, uint32_t nowMs, uint32_t nowS, const RadioInfo& radio) {
  nowS_ = nowS;
  c.clear();
  switch (tab) {
    case 0: drawCiv(c, nowMs); break;
    case 1: drawPeers(c, nowS); break;
    case 2: drawLog(c); break;
    default: drawRadio(c, radio); break;
  }
  drawHeader(c, radio);
  drawTabs(c, radio);
  drawToast(c, nowMs);
  if (mode_ == Mode::ConfirmReset) drawReset(c);
  if (mode_ == Mode::Name) drawName(c, nowMs);
  if (mode_ == Mode::Code) drawCode(c, nowMs);
  if (confirmQuit_) drawQuit(c);
}

}  // namespace cz
