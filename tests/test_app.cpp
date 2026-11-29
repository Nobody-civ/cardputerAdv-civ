// App-layer tests: tones, config, UI behaviour, key mapping, drawing. Run: make test
#include <linux/input.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include "../app/config.h"
#include "../app/mirror.h"
#include "../app/platform_linux.h"
#include "../app/tones.h"
#include "../app/ui.h"
#include "../app/scene.h"
#include "../core/attest_key.h"
#include "../core/codes.h"
#include "../core/ed25519.h"
#include "../core/seal.h"

using namespace cz;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define RUN(fn) do { std::printf("%-44s", #fn); int before = g_fail; fn(); std::printf("%s\n", g_fail == before ? "ok" : "FAILED"); } while (0)

static int peak(const std::vector<int16_t>& v) { int p = 0; for (int16_t s : v) p = std::max(p, std::abs(static_cast<int>(s))); return p; }

void test_tones() {
  EventKind kinds[] = {EventKind::Milestone, EventKind::Discovery, EventKind::Alliance, EventKind::Danger};
  std::vector<std::vector<int16_t>> t;
  for (EventKind k : kinds) {
    auto v = makeTone(k, 2);
    CHECK(v.size() > kToneRate / 4 && v.size() < kToneRate * 2);           // a quarter second to two seconds
    CHECK(peak(v) > 3000 && peak(v) < 32767);                              // audible, never clipping
    t.push_back(v);
  }
  for (size_t i = 0; i < t.size(); i++) for (size_t j = i + 1; j < t.size(); j++) CHECK(t[i] != t[j]);   // each alert sounds different
  CHECK(makeTone(EventKind::Info, 2).empty());                             // log-only events make no noise
  for (EventKind k : kinds) { int p0 = peak(makeTone(k, 0)), p3 = peak(makeTone(k, 3)); CHECK(p0 > 0 && p3 > p0 * 3); }   // volume steps are real
  CHECK(peak(makeTone(EventKind::Milestone, -5)) == peak(makeTone(EventKind::Milestone, 0)) && peak(makeTone(EventKind::Milestone, 99)) == peak(makeTone(EventKind::Milestone, 3)));
  auto w = wavFile(makeTone(EventKind::Discovery, 1));
  CHECK(w.size() > 44 && w[0] == 'R' && w[8] == 'W' && w[12] == 'f' && w[36] == 'd');
  uint32_t dataLen = w[40] | (w[41] << 8) | (w[42] << 16) | (static_cast<uint32_t>(w[43]) << 24);
  CHECK(dataLen == w.size() - 44);
  uint32_t rate = w[24] | (w[25] << 8) | (w[26] << 16);
  CHECK(rate == static_cast<uint32_t>(kToneRate));
}

void test_config() {
  AppConfig c; std::string err;
  CHECK(parseAppConfig("# settings\npolicy = ble_only\nsound = 0\nvolume = 3\nseconds_per_tick = 30\nuse_gps=0\naudio_device = hw:1,0\nbusy_gpio = 23\n", c, err));
  CHECK(c.mode == RadioMode::BleOnly && !c.sound && c.volume == 3 && c.secondsPerTick == 30 && !c.useGps && c.audioDevice == "hw:1,0");   // unknown radio keys are ignored here
  AppConfig d;
  CHECK(d.mode == RadioMode::LoraPlusBle && d.sound && d.secondsPerTick == 60 && d.useLora && d.useBle);   // defaults: both radios, one turn a minute
  CHECK(!parseAppConfig("policy = banana\n", d, err) && err.find("policy") != std::string::npos);
  CHECK(!parseAppConfig("volume = 4\n", d, err));
  CHECK(!parseAppConfig("seconds_per_tick = 0\n", d, err));
  CHECK(!parseAppConfig("seconds_per_tick = 100000\n", d, err));
  AppConfig e; CHECK(loadAppConfig("/nonexistent/path.conf", e, err) && e.volume == 2);   // missing file = defaults
}

void test_key_mapping() {
  CHECK(Keyboard::mapKey(KEY_Z) == Key::Left && Keyboard::mapKey(KEY_C) == Key::Right);     // Z left, C right
  CHECK(Keyboard::mapKey(KEY_F) == Key::Up && Keyboard::mapKey(KEY_X) == Key::Down);        // F up, X down
  CHECK(Keyboard::mapKey(KEY_LEFT) == Key::Left && Keyboard::mapKey(KEY_RIGHT) == Key::Right && Keyboard::mapKey(KEY_UP) == Key::Up && Keyboard::mapKey(KEY_DOWN) == Key::Down);
  CHECK(Keyboard::mapKey(KEY_W) == Key::None && Keyboard::mapKey(KEY_A) == Key::None && Keyboard::mapKey(KEY_S) == Key::None && Keyboard::mapKey(KEY_D) == Key::None);   // old keys are gone
  CHECK(Keyboard::mapKey(KEY_COMMA) == Key::None && Keyboard::mapKey(KEY_SLASH) == Key::None && Keyboard::mapKey(KEY_SEMICOLON) == Key::None && Keyboard::mapKey(KEY_DOT) == Key::None);
  CHECK(Keyboard::mapKey(KEY_ENTER) == Key::Enter && Keyboard::mapKey(KEY_ESC) == Key::Esc && Keyboard::mapKey(KEY_TAB) == Key::Tab);
  CHECK(Keyboard::mapKey(KEY_1) == Key::N1 && Keyboard::mapKey(KEY_4) == Key::N4 && Keyboard::mapKey(KEY_M) == Key::M && Keyboard::mapKey(KEY_Q) == Key::Q);
  CHECK(Keyboard::mapKey(KEY_F12) == Key::None && Keyboard::mapKey(0) == Key::None);
}

void test_formatting() {
  CHECK(Ui::fmtNum(0) == "0" && Ui::fmtNum(999) == "999" && Ui::fmtNum(1234) == "1.2k" && Ui::fmtNum(2500000) == "2.5M" && Ui::fmtNum(3.2e9) == "3.2B");
  CHECK(Ui::fmtAgo(3) == "now" && Ui::fmtAgo(45) == "45s" && Ui::fmtAgo(600) == "10m" && Ui::fmtAgo(7200) == "2h" && Ui::fmtAgo(3 * 86400) == "3d");
  auto w = Ui::wrap("the quick brown fox jumps over the lazy dog", 15);
  CHECK(w.size() == 3 && w[0] == "the quick brown" && w[1] == "fox jumps over" && w[2] == "the lazy dog");
  for (auto& l : Ui::wrap("supercalifragilisticexpialidocious", 10)) CHECK(l.size() <= 10);          // long words are split
  CHECK(Ui::wrap("", 10).empty());
  CHECK(Canvas::fit("short", 100) == "short" && Canvas::fit("a very long name indeed", 60) == "a very l..");
}

void test_ui_navigation_and_quit() {
  Engine e(5);
  Ui ui(e);
  CHECK(ui.tab == 0);
  ui.handleKey(Key::Right); CHECK(ui.tab == 1);
  ui.handleKey(Key::Tab); CHECK(ui.tab == 2);
  ui.handleKey(Key::Left); ui.handleKey(Key::Left); CHECK(ui.tab == 0);
  ui.handleKey(Key::Left); CHECK(ui.tab == 3);                             // wraps
  ui.handleKey(Key::N2); CHECK(ui.tab == 1);
  ui.handleKey(Key::Down); ui.handleKey(Key::Up); CHECK(ui.selectedPeer() == 0);   // no peers: selection stays valid
  ui.handleKey(Key::N3);
  for (int i = 0; i < 200; i++) ui.handleKey(Key::Down);
  CHECK(ui.logScroll() <= std::max(0, static_cast<int>(e.log.events.size()) - 1));            // scrolling is bounded
  for (int i = 0; i < 400; i++) ui.handleKey(Key::Up);
  CHECK(ui.logScroll() == 0);
  ui.handleKey(Key::N4);
  CHECK(ui.settings.volume == 2); ui.handleKey(Key::Up); ui.handleKey(Key::Up); CHECK(ui.settings.volume == 3);
  for (int i = 0; i < 9; i++) ui.handleKey(Key::Down);
  CHECK(ui.settings.volume == 0);
  ui.handleKey(Key::M); CHECK(!ui.settings.sound); ui.handleKey(Key::M); CHECK(ui.settings.sound);

  // quitting needs confirmation; anything else cancels
  CHECK(ui.handleKey(Key::Esc) == UiAction::None && ui.confirmingQuit());
  CHECK(ui.handleKey(Key::Left) == UiAction::None && !ui.confirmingQuit());
  ui.handleKey(Key::Q); CHECK(ui.confirmingQuit());
  CHECK(ui.handleKey(Key::Enter) == UiAction::Quit);
  ui.handleKey(Key::None);                                                // harmless
}

void test_clean_name_rename_and_reset() {
  CHECK(cleanName("  Hello   World!! ") == "Hello World");
  CHECK(cleanName("Abcdefghijklmnopqrs") == "Abcdefghijkl");
  CHECK(cleanName("O'Neil-3") == "O'Neil-3");
  CHECK(cleanName("@#$%").empty() && cleanName("").empty() && cleanName("   ").empty());
  CHECK(cleanName("Zoë").find('\xC3') == std::string::npos);
  Engine e(5);
  for (int i = 0; i < 3000; i++) e.tick();
  uint32_t oldId = e.civ.id;
  CHECK(e.civ.eraIdx() > 0);
  CHECK(!e.rename("###") && e.civ.name.size() > 0);
  CHECK(e.rename("  Gary's Folk ") && e.civ.name == "Gary's Folk");
  e.resetCivilization("Newbies");
  CHECK(e.civ.name == "Newbies" && e.civ.techsKnown() == 0 && e.civ.eraIdx() == 0 && e.civ.tick == 0 && e.civ.id != oldId && e.civ.id != 0);
  CHECK(e.dip.peers.empty() && e.log.events.size() == 1);
  e.resetCivilization("");
  CHECK(!e.civ.name.empty());
  e.resetCivilization("%%%");
  CHECK(!e.civ.name.empty());
  for (int i = 0; i < 200; i++) e.tick();            // the new civilization lives on
  CHECK(e.civ.pop() > 0);
  Engine r(6);
  CHECK(r.deserialize(e.serialize()) && r.civ.name == e.civ.name);   // saves fine after a reset
}

void test_ui_naming_and_reset_flow() {
  Engine e(9);
  for (int i = 0; i < 500; i++) e.tick();
  Ui ui(e);
  std::string before = e.civ.name;
  // keys on other tabs do nothing; on Radio tab N opens rename
  ui.handleKey(Key::N); CHECK(!ui.textMode());
  ui.tab = 3; ui.handleKey(Key::N); CHECK(ui.textMode());
  for (char ch : std::string("zed the great-world!!!")) ui.handleChar(ch);
  CHECK(ui.nameBuffer() == "Zed The Grea");                           // capitalised words, 12 character limit, junk ignored
  ui.handleKey(Key::Backspace); ui.handleKey(Key::Backspace); CHECK(ui.nameBuffer() == "Zed The Gr");
  CHECK(ui.handleKey(Key::Q) == UiAction::None && ui.textMode());     // letters do not navigate or quit while typing
  ui.handleKey(Key::Enter);
  CHECK(!ui.textMode() && e.civ.name == "Zed The Gr" && ui.takeSaveRequest() && !ui.takeSaveRequest());
  // empty + Enter takes the generated suggestion; Tab rerolls
  ui.tab = 3; ui.handleKey(Key::N);
  std::string s1 = ui.nameSuggestion(); ui.handleKey(Key::Tab); std::string s2 = ui.nameSuggestion();
  CHECK(!s1.empty() && !s2.empty() && s1 != s2);
  ui.handleKey(Key::Enter); CHECK(e.civ.name == s2);
  // Esc cancels a rename
  ui.takeSaveRequest();
  std::string kept = e.civ.name;
  ui.tab = 3; ui.handleKey(Key::N); ui.handleChar('x'); ui.handleKey(Key::Esc);
  CHECK(!ui.textMode() && e.civ.name == kept && !ui.takeSaveRequest());
  // reset: needs a confirm, then a name; Esc at the name step abandons the whole reset
  int techs = e.civ.techsKnown(); uint32_t id = e.civ.id;
  ui.tab = 3; ui.handleKey(Key::R); CHECK(ui.confirmingReset());
  ui.handleKey(Key::Left); CHECK(!ui.confirmingReset() && e.civ.id == id);
  ui.handleKey(Key::R); ui.handleKey(Key::Enter); CHECK(ui.textMode() && e.civ.id == id);
  ui.handleKey(Key::Esc); CHECK(!ui.textMode() && e.civ.id == id && e.civ.techsKnown() == techs);
  ui.handleKey(Key::R); ui.handleKey(Key::Enter); for (char ch : std::string("fresh")) ui.handleChar(ch);
  ui.handleKey(Key::Enter);
  CHECK(e.civ.name == "Fresh" && e.civ.techsKnown() == 0 && e.civ.id != id && ui.takeSaveRequest() && ui.tab == 0);
  // first start: Esc accepts the suggestion instead of cancelling
  Engine f(10); Ui u2(f);
  u2.promptName(true, true); std::string sug = u2.nameSuggestion(); u2.handleKey(Key::Esc);
  CHECK(!u2.textMode() && f.civ.name == sug);
  // dialogs draw at both sizes without trouble
  RadioInfo ri; Canvas big, small(240, 135);
  for (Canvas* cv : {&big, &small}) {
    ui.tab = 3; ui.render(*cv, 0, 1700000000, ri);
    ui.handleKey(Key::R); ui.render(*cv, 0, 1700000000, ri); ui.handleKey(Key::Enter); ui.handleChar('a'); ui.render(*cv, 600, 1700000000, ri);
    ui.handleKey(Key::Esc);
  }
  ui.handleChar('q'); CHECK(true);                                     // typing outside text mode is ignored
}

void test_scene_animates_stays_inside_and_is_deterministic() {
  for (int era = 0; era < ERA_COUNT; era++) {
    Canvas a(240, 100), b(240, 100), c2(240, 100);
    const int X = 10, Y = 20, W = 200, H = 56;
    drawScene(a, X, Y, W, H, era, 12345, 7, 500);
    drawScene(b, X, Y, W, H, era, 12345, 7, 500);
    drawScene(c2, X, Y, W, H, era, 15000, 7, 500);
    CHECK(std::memcmp(a.data(), b.data(), 240 * 100 * 2) == 0);          // pure function of the clock
    CHECK(std::memcmp(a.data(), c2.data(), 240 * 100 * 2) != 0);         // and it moves
    bool outside = false;
    for (int y = 0; y < 100; y++) for (int x = 0; x < 240; x++)
      if ((x < X || x >= X + W || y < Y || y >= Y + H) && a.get(x, y) != col::bg) outside = true;
    CHECK(!outside);                                                      // never paints beyond its rectangle
  }
  Canvas t(240, 100), t2(240, 100);
  drawScene(t, 0, 0, 30, 20, 3, 0, 1, 10); CHECK(true);                    // too small: draws nothing, no crash
  drawScene(t2, 0, 0, 240, 56, 99, 1000, 1, 10); drawScene(t2, 0, 0, 240, 56, -5, 1000, 1, 10);   // out-of-range eras clamp
  CHECK(sceneActorCount(1) == 2 && sceneActorCount(100) == 3 && sceneActorCount(1000000) == 6);
  Canvas e0(240, 60), e8(240, 60);
  drawScene(e0, 0, 0, 240, 56, 0, 5000, 3, 100); drawScene(e8, 0, 0, 240, 56, 8, 5000, 3, 100);
  CHECK(std::memcmp(e0.data(), e8.data(), 240 * 60 * 2) != 0);             // each era looks different
  for (uint32_t t0 = 0; t0 < 200000; t0 += 7919) { drawScene(t, 0, 0, 240, 56, 6, t0, 2, 5000); drawScene(t, 0, 0, 240, 56, 11, t0, 2, 90000); }   // soak
}

void test_keyboard_text_mapping() {
  CHECK(Keyboard::mapChar(KEY_A) == 'a' && Keyboard::mapChar(KEY_Z) == 'z' && Keyboard::mapChar(KEY_P) == 'p' && Keyboard::mapChar(KEY_M) == 'm');
  CHECK(Keyboard::mapChar(KEY_1) == '1' && Keyboard::mapChar(KEY_9) == '9' && Keyboard::mapChar(KEY_0) == '0');
  CHECK(Keyboard::mapChar(KEY_SPACE) == ' ' && Keyboard::mapChar(KEY_MINUS) == '-' && Keyboard::mapChar(KEY_ENTER) == 0 && Keyboard::mapChar(KEY_F12) == 0);
  for (int k = KEY_A; k <= KEY_Z; k++) { char ch = Keyboard::mapChar(k); if (k == KEY_A) CHECK(ch == 'a'); }
  CHECK(Keyboard::mapKey(KEY_BACKSPACE) == Key::Backspace && Keyboard::mapKey(KEY_R) == Key::R && Keyboard::mapKey(KEY_N) == Key::N);
  CHECK(Mirror::keyFromByte('r') == Key::R && Mirror::keyFromByte('n') == Key::N && Mirror::keyFromByte(127) == Key::Backspace);
}


// ------------------------------------------------------------------ secret codes, unlock, attestation
static std::string grouped(const std::string& s) { std::string o; for (size_t i = 0; i < s.size(); i++) { if (i && i % 4 == 0) o += '-'; o += s[i]; } return o; }
static SealedEra testEra() {
  SealedEra e; e.name = "Test Beyond"; e.year = "No Time"; e.lines = {"line one", "line two"};
  e.script = {1, 0, 0, 20, 60, 10, 90, 7, 40, 200, 200, 255, 3, 128, 128, 40, 5, 10, 255, 255, 255, 255, 6, 128, 128, 80, 8, 6, 5, 255, 220, 120};
  return e;
}
// An engine set up as the developer's device (or a plain one) for a given test key.
static void armEngine(Engine& e, const uint8_t seed[32]) {
  uint8_t pk[32]; ed25519_pubkey(seed, pk);
  std::memcpy(e.attest.pub, pk, 32);
  e.sealedBlob = sealBlob(packSealedEra(testEra()), seed);
}

void test_code_helpers_and_sealing() {
  CHECK(normalizeCode("abcd-efgh jkmn") == "ABCDEFGHJKMN" && normalizeCode("o0il1") == "00111" && normalizeCode("ab@c").empty() && normalizeCode("").empty());
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = static_cast<uint8_t>(i * 37 + 5);
  std::string enc = base32Encode(seed, 32); uint8_t back[32] = {0};
  CHECK(enc.size() == 52 && base32Decode(enc, back, 32) && std::memcmp(seed, back, 32) == 0);
  CHECK(!base32Decode(enc.substr(1), back, 32) && !base32Decode(enc + "0", back, 32) && !base32Decode(std::string(52, 'U'), back, 32));
  uint8_t h1[8], h2[8]; codeHash("ABCDEFGHJKMNPQRS", h1); codeHash("ABCDEFGHJKMNPQRT", h2); CHECK(std::memcmp(h1, h2, 8) != 0);
  // sealing: round trip, wrong secret, any single-bit damage
  auto plain = packSealedEra(testEra()); auto blob = sealBlob(plain, seed);
  std::vector<uint8_t> out; CHECK(unsealBlob(blob.data(), blob.size(), seed, out) && out == plain);
  uint8_t other[32]; std::memcpy(other, seed, 32); other[7] ^= 1;
  CHECK(!unsealBlob(blob.data(), blob.size(), other, out));
  CHECK(std::search(blob.begin(), blob.end(), plain.begin() + 1, plain.begin() + 6) == blob.end());     // plaintext is not visible in the blob
  int accepted = 0; for (size_t i = 0; i < blob.size() * 8; i += 7) { auto b = blob; b[i / 8] ^= static_cast<uint8_t>(1u << (i % 8)); if (unsealBlob(b.data(), b.size(), seed, out)) accepted++; }
  CHECK(accepted == 0);
  CHECK(!unsealBlob(blob.data(), blob.size() - 1, seed, out) && !unsealBlob(blob.data(), 3, seed, out));
  SealedEra e; CHECK(parseSealedEra(plain, e) && e.name == "Test Beyond" && e.year == "No Time" && e.lines.size() == 2 && e.script == testEra().script && e.active);
  Rng r(3); for (int i = 0; i < 2000; i++) { std::vector<uint8_t> junk(r.irange(0, 80)); for (auto& b : junk) b = static_cast<uint8_t>(r.next()); SealedEra x; parseSealedEra(junk, x); }
  // what ships in the app
  bool nonzero = false; for (int i = 0; i < 32; i++) nonzero |= kAttestPub[i] != 0;
  CHECK(nonzero);
  Engine plainEngine(1); std::string msg;
  Rng rr(11); int hits = 0;
  for (int i = 0; i < 20; i++) { uint8_t sd[32]; for (auto& b : sd) b = static_cast<uint8_t>(rr.next()); plainEngine.redeemCode(grouped(base32Encode(sd, 32)), 1000000 + i * 1000, msg); hits += plainEngine.secretActive(); }
  CHECK(hits == 0);
}

void test_benefit_codes() {
  CodeBook book;
  book.add("AAAA-BBBB-CCCC-DDDD", CodeKind::Knowledge, 0, 700);
  book.add("EEEE-FFFF-GGGG-HHHH", CodeKind::Resources, 2, 900);
  book.add("JJJJ-KKKK-MMMM-NNNN", CodeKind::Population, 0, 300);
  book.add("PPPP-QQQQ-RRRR-SSSS", CodeKind::Techs, 0, 3);
  Engine e(8); e.codeBook = &book; std::string msg;
  for (int i = 0; i < 40; i++) e.tick();
  float k0 = e.civ.res[KNOW], s0 = e.civ.res[STONE], p0 = e.civ.popf; int t0 = e.civ.techsKnown();
  CHECK(e.redeemCode("aaaa bbbb cccc dddd", 100, msg) && e.civ.res[KNOW] == k0 + 700 && msg.find("knowledge") != std::string::npos);
  CHECK(!e.redeemCode("AAAA-BBBB-CCCC-DDDD", 101, msg) && msg.find("already") != std::string::npos);      // single use
  CHECK(e.redeemCode("EEEEFFFFGGGGHHHH", 102, msg) && e.civ.res[STONE] == s0 + 900);
  CHECK(e.redeemCode("JJJJ-KKKK-MMMM-NNNN", 103, msg) && e.civ.popf > p0);
  CHECK(e.redeemCode("PPPP-QQQQ-RRRR-SSSS", 104, msg) && e.civ.techsKnown() == t0 + 3);
  // a save remembers used codes
  Engine f(9); f.codeBook = &book; CHECK(f.deserialize(e.serialize()));
  CHECK(!f.redeemCode("EEEE-FFFF-GGGG-HHHH", 200, msg) && msg.find("already") != std::string::npos);
  // wrong guesses: rejected, then locked out after five, then allowed again
  Engine g(10); g.codeBook = &book;
  for (int i = 0; i < 5; i++) CHECK(!g.redeemCode("ZZZZ-ZZZZ-ZZZZ-ZZZ" + std::to_string(i % 10), 1000 + i, msg));
  CHECK(!g.redeemCode("AAAA-BBBB-CCCC-DDDD", 1010, msg) && msg.find("Too many") != std::string::npos);   // even a right code waits
  CHECK(g.redeemCode("AAAA-BBBB-CCCC-DDDD", 1000 + 400, msg));
  CHECK(!g.redeemCode("", 3000, msg) && !g.redeemCode("not a code!", 3001, msg));
  // saves from before this feature (no extension block) still load
  Engine h(12); auto d = h.serialize(); d.resize(d.size() - 9); auto crc = crc32(d.data(), d.size());
  for (int i = 0; i < 4; i++) d.push_back(static_cast<uint8_t>(crc >> (8 * i)));
  Engine h2(13); CHECK(h2.deserialize(d) && h2.civ.name == h.civ.name);
}

// run two engines in lock-step with a radio-less "air": everything one sends the other hears
static int gifts(const Engine& e) { int n = 0; for (auto& ev : e.log.events) if (ev.text.find("visitor") != std::string::npos) n++; return n; }
static void talk(Engine& a, Engine& b, uint32_t& now, int steps, std::vector<std::vector<uint8_t>>* tapA = nullptr) {
  for (int i = 0; i < steps; i++) {
    now += 5; a.poll(now); b.poll(now);
    for (auto& f : a.takeOutbox()) { if (tapA) tapA->push_back(f); b.onPacket(f.data(), f.size(), now); }
    for (auto& f : b.takeOutbox()) a.onPacket(f.data(), f.size(), now);
  }
}

void test_unlock_and_attestation() {
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = static_cast<uint8_t>(i * 11 + 3);
  const std::string code = grouped(base32Encode(seed, 32));
  Engine dev(21); armEngine(dev, seed); std::string msg;
  uint8_t wrong[32]; std::memcpy(wrong, seed, 32); wrong[0] ^= 4;
  CHECK(!dev.redeemCode(grouped(base32Encode(wrong, 32)), 100, msg) && !dev.secretActive() && msg == "Code not recognized.");
  CHECK(dev.redeemCode(code.substr(0, 20) + code.substr(20), 101, msg) && dev.secretActive() && dev.sealedEra.name == "Test Beyond");
  CHECK(dev.civ.techsKnown() == TECH_COUNT && dev.civ.eraIdx() == ERA_COUNT - 1 && dev.civ.pop() > 1000000 && dev.attest.beaconFlags() == 1);
  for (int i = 0; i < 100; i++) dev.tick();
  CHECK(dev.civ.pop() > 1000000 && !dev.civ.starving);
  // survives save/load; a plain device never gets it by loading
  Engine dev2(22); armEngine(dev2, seed); CHECK(dev2.deserialize(dev.serialize()) && dev2.secretActive() && dev2.attest.signer);
  Engine nodev(23); CHECK(nodev.deserialize(dev.serialize()) && !nodev.secretActive() && !nodev.attest.signer);   // no key/blob: stays dormant
  dev2.resetCivilization("Again"); CHECK(!dev2.secretActive() && !dev2.attest.signer && dev2.civ.techsKnown() == 0);

  // a neighbour that meets the developer's device gets a large research gift, once per cooldown
  Engine a(31); armEngine(a, wrong); Engine b(32); armEngine(b, seed);   // b trusts the dev key, a is armed with the wrong pub (control)
  Engine dv(33); armEngine(dv, seed); dv.redeemCode(code, 50, msg);
  uint32_t now = 1700000000; int before = b.civ.techsKnown(); float k0 = b.civ.res[KNOW];
  talk(dv, b, now, 400);
  CHECK(b.civ.techsKnown() >= before + 4 && b.civ.res[KNOW] > k0 + 700);
  bool saw = false; for (auto& ev : b.log.events) if (ev.text.find("visitor") != std::string::npos) saw = true; CHECK(saw);
  CHECK(gifts(b) == 1);
  talk(dv, b, now, 400); CHECK(gifts(b) == 1);                                          // cooldown: no second gift
  now += 25 * 3600; talk(dv, b, now, 300); CHECK(gifts(b) == 2);                         // a day later, again
  // a device with a different key cannot trigger it, nor can a device that does not trust the key
  Engine fake(41); armEngine(fake, wrong); std::memcpy(fake.attest.pub, b.attest.pub, 32);       // knows the right public key but not the secret
  fake.attest.signer = true; std::memcpy(fake.attest.seed, wrong, 32);                           // signs with the wrong secret
  Engine victim(42); armEngine(victim, seed); talk(fake, victim, now, 400);
  CHECK(gifts(victim) == 0);
  Engine skeptic(43); std::memset(skeptic.attest.pub, 0, 32); Engine dv2(44); armEngine(dv2, seed); dv2.redeemCode(code, 50, msg);
  talk(dv2, skeptic, now, 400); CHECK(gifts(skeptic) == 0);
  // replaying a recorded proof does not work on another device
  Engine d3(51); armEngine(d3, seed); d3.redeemCode(code, 50, msg); Engine r1(52); armEngine(r1, seed); Engine r2(53); armEngine(r2, seed);
  std::vector<std::vector<uint8_t>> tap; uint32_t n2 = 1710000000; talk(d3, r1, n2, 400, &tap);
  CHECK(gifts(r1) == 1);
  for (int i = 0; i < 60; i++) { n2 += 5; r2.poll(n2); r2.takeOutbox(); for (auto& f : tap) { Frame fr; if (decodeFrame(f.data(), f.size(), fr)) { auto g = encodeFrame(fr.type, fr.src, r2.civ.id, fr.payload); r2.onPacket(g.data(), g.size(), n2); } } }
  CHECK(gifts(r2) == 0);
  // ordinary beacons still look like Pre-Singularity to everyone else
  Frame fr; bool found = false; dv.poll(now + 100000); for (auto& f : dv.takeOutbox()) if (decodeFrame(f.data(), f.size(), fr) && fr.type == PKT_BEACON) { found = true; CHECK(fr.payload[12] == ERA_COUNT - 1); }
  CHECK(found);
}


void test_pre_singularity_joins_collective() {
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = static_cast<uint8_t>(i * 13 + 9);
  const std::string code = grouped(base32Encode(seed, 32)); std::string msg;
  Engine dv(71); armEngine(dv, seed); dv.redeemCode(code, 50, msg);
  // a people at the Pre-Singularity phase joins; an earlier one just gets research
  Engine late(72); armEngine(late, seed); late.civ.techMask = (1ull << 33) - 1ull; late.civ.popf = 5000;
  CHECK(late.civ.eraIdx() == ERA_COUNT - 1 && !late.member);
  Engine early(73); armEngine(early, seed);
  uint32_t now = 1720000000; talk(dv, late, now, 400); talk(dv, early, now, 400);
  CHECK(late.member && gifts(late) == 0 && late.civ.techsKnown() == TECH_COUNT && late.civ.pop() >= 1000000);
  bool saw = false; for (auto& ev : late.log.events) if (ev.text.find("part of the Singularity") != std::string::npos) saw = true; CHECK(saw);
  CHECK(!early.member && gifts(early) == 1);
  for (int i = 0; i < 50; i++) late.tick();
  CHECK(late.civ.pop() >= 1000000 && !late.civ.starving && !late.secretActive());      // joined, but not the developer's device
  // it is remembered, and is only for those who were there
  Engine copy(74); armEngine(copy, seed); CHECK(copy.deserialize(late.serialize()) && copy.member && !copy.secretActive());
  // a device without the developer's proof never joins, and a fake cannot make it happen
  Engine fake(75); armEngine(fake, seed); fake.attest.signer = true; uint8_t bad[32]; std::memcpy(bad, seed, 32); bad[3] ^= 9; std::memcpy(fake.attest.seed, bad, 32);
  Engine victim(76); armEngine(victim, seed); victim.civ.techMask = (1ull << 33) - 1ull; talk(fake, victim, now, 400);
  CHECK(!victim.member);
  Engine solo(77); solo.civ.techMask = (1ull << 33) - 1ull; Engine other(78); other.civ.techMask = (1ull << 33) - 1ull; talk(other, solo, now, 300); CHECK(!solo.member && !other.member);
  // starting over leaves the collective; the UI shows the membership
  Ui ui(late); RadioInfo ri; Canvas big, small(240, 135);
  ui.render(big, 1000, 5000, ri); ui.render(small, 1000, 5000, ri);
  int lit = 0; for (int y = 22; y < 60; y++) for (int x = 10; x < 300; x++) if (big.get(x, y) != col::bg) lit++;
  CHECK(lit > 3000);
  late.resetCivilization("Fresh"); CHECK(!late.member && late.civ.techsKnown() == 0);
  // gift already used up: the collective cannot be joined twice (cooldown record survives the reset)
  talk(dv, late, now, 300); CHECK(!late.member);
}

void test_code_screen_and_script_scene() {
  CodeBook book; book.add("AAAA-BBBB-CCCC-DDDD", CodeKind::Knowledge, 0, 700);
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = static_cast<uint8_t>(i * 7 + 1);
  Engine e(60); armEngine(e, seed); e.codeBook = &book; Ui ui(e);
  RadioInfo ri; Canvas big, small(240, 135);
  ui.handleKey(Key::K); CHECK(!ui.enteringCode());                       // only on screen 4
  ui.tab = 3; ui.handleKey(Key::K); CHECK(ui.enteringCode() && ui.textMode());
  for (char ch : std::string("aaaa-bbbb-cccc-dddd")) ui.handleChar(ch);
  CHECK(ui.codeBuffer() == "AAAA-BBBB-CCCC-DDDD");
  ui.handleChar('!'); ui.handleChar(' '); CHECK(ui.codeBuffer().size() == 19);
  ui.handleKey(Key::Backspace); ui.handleChar('D'); ui.render(big, 0, 5000, ri); ui.render(small, 0, 5000, ri);
  float k0 = e.civ.res[KNOW];
  ui.handleKey(Key::Enter); CHECK(e.civ.res[KNOW] == k0 + 700 && ui.codeMessage().find("accepted") != std::string::npos && ui.codeBuffer().empty() && ui.takeSaveRequest());
  ui.render(big, 0, 5000, ri); ui.render(small, 0, 5000, ri);
  for (char ch : std::string("zzzz")) ui.handleChar(ch);
  ui.handleKey(Key::Enter); CHECK(ui.codeMessage() == "Code not recognized." && !ui.takeSaveRequest());
  ui.handleKey(Key::Q); CHECK(ui.enteringCode());                         // letters never quit while typing
  for (char ch : grouped(base32Encode(seed, 32))) ui.handleChar(ch);
  for (int i = 0; i < 10; i++) ui.handleChar('0');                        // over-long input is capped
  CHECK(ui.codeBuffer().size() <= 64);
  ui.handleKey(Key::Esc); CHECK(!ui.enteringCode());
  ui.handleKey(Key::K); for (char ch : grouped(base32Encode(seed, 32))) ui.handleChar(ch);
  ui.handleKey(Key::Enter); CHECK(e.secretActive());
  ui.handleKey(Key::Esc); ui.tab = 0; ui.render(big, 1000, 5000, ri); ui.render(small, 1000, 5000, ri);
  Canvas a(240, 100), b(240, 100); drawScript(a, 10, 10, 200, 60, testEra().script, 3000); drawScript(b, 10, 10, 200, 60, testEra().script, 3000);
  CHECK(std::memcmp(a.data(), b.data(), 240 * 100 * 2) == 0);
  int lit = 0, outside = 0; for (int y = 0; y < 100; y++) for (int x = 0; x < 240; x++) { bool in = x >= 10 && x < 210 && y >= 10 && y < 70; if (a.get(x, y) != col::bg) { lit++; if (!in) outside++; } }
  CHECK(lit > 3000 && outside == 0);
  Rng r(5);
  for (int i = 0; i < 3000; i++) { std::vector<uint8_t> junk(r.irange(0, 300)); for (auto& v : junk) v = static_cast<uint8_t>(r.next()); Canvas c2(240, 100); drawScript(c2, 10, 10, 200, 60, junk, r.next() % 100000);
    for (int y = 0; y < 100; y++) for (int x = 0; x < 240; x++) if ((x < 10 || x >= 210 || y < 10 || y >= 70) && c2.get(x, y) != col::bg) { CHECK(false); y = 100; break; } }
  drawScript(a, 0, 0, 4, 4, testEra().script, 0); drawScript(a, 0, 0, 100, 60, {}, 0);   // tiny/empty: harmless
}

void test_ui_small_screen_keeps_tab_bar() {  // Cardputer-Adv: 240x135
  Engine a(1), b(2);
  uint32_t now = 1700000000;
  RadioInfo ri; ri.status = "LoRa + Bluetooth"; ri.lora = ri.ble = true; ri.note = "Bluetooth: bind hci0: Device or resource busy";
  Ui ui(a); Canvas cv(240, 135);
  CHECK(cv.w() == 240 && cv.h() == 135);
  for (int i = 0; i < 1500; i++) {
    a.tick(); b.tick();
    if (i % 5 == 0) { now += 20; a.poll(now); b.poll(now); for (auto& f : a.takeOutbox()) b.onPacket(f.data(), f.size(), now); for (auto& f : b.takeOutbox()) a.onPacket(f.data(), f.size(), now); }
  }
  for (int t = 0; t < 4; t++) {
    ui.tab = t; ui.render(cv, 1000, now, ri);
    int lit = 0; for (int i = 0; i < 240 * 135; i++) if (cv.data()[i] != col::bg) lit++;
    CHECK(lit > 500);
    CHECK(cv.get(0, 135 - 14) != col::bg);                                   // tab bar is present and on-screen
  }
  ui.toast(EventKind::Discovery, "A long toast that needs wrapping across several lines on a small screen", 0);
  ui.render(cv, 1000, now, ri);
  ui.handleKey(Key::Esc); ui.render(cv, 1000, now, ri);
}

void test_ui_rendering_never_crashes_and_draws() {
  Engine a(1), b(2);
  uint32_t now = 1700000000;
  RadioInfo ri; ri.status = "LoRa + Bluetooth"; ri.lora = ri.ble = true; ri.gpsAlive = true; ri.gpsFix = true; ri.lat = 40.7; ri.lon = -74.0; ri.sats = 7;
  ri.note = "Bluetooth: bind hci0: Device or resource busy (adapter in use: stop the bluetooth service)";
  Ui ui(a); Canvas cv;
  for (int i = 0; i < 1500; i++) {
    a.tick(); b.tick();
    if (i % 5 == 0) { now += 20; a.poll(now); b.poll(now); for (auto& f : a.takeOutbox()) b.onPacket(f.data(), f.size(), now); for (auto& f : b.takeOutbox()) a.onPacket(f.data(), f.size(), now); }
    if (i % 100 == 0) {
      for (int t = 0; t < 4; t++) { ui.tab = t; ui.render(cv, i, now, ri); }
      ui.toast(EventKind::Danger, "A raid! Kaleth attacked and stole 40 food from your stores while you were not looking!", i);
      ui.render(cv, i, now, ri);
    }
  }
  CHECK(a.dip.peers.size() == 1);
  ui.tab = 0; ui.render(cv, 100000, now, ri);
  int lit = 0; for (int i = 0; i < kW * kH; i++) if (cv.data()[i] != col::bg) lit++;
  CHECK(lit > 2000);                                                        // something real was drawn
  ui.tab = 1; for (int i = 0; i < 50; i++) ui.handleKey(Key::Down); ui.render(cv, 100000, now, ri);
  CHECK(ui.selectedPeer() == 0);                                           // one peer: selection clamps
  RadioInfo none; ui.tab = 3; ui.render(cv, 100000, now, none);
  ui.handleKey(Key::Esc); ui.render(cv, 100000, now, none);                  // quit dialog draws too
  CHECK(cv.get(40, 50) != col::bg || cv.get(60, 60) != col::bg);

  // canvas edge safety: drawing outside the screen is clipped, not a crash
  cv.text(-30, -5, "offscreen", col::text); cv.text(kW - 4, kH - 4, "clipped", col::text, Font::Big); cv.rect(-10, -10, 1000, 1000, col::bg); cv.bar(0, 0, 10, 4, 5.f, col::good); cv.bar(0, 0, 10, 4, -2.f, col::good);
  CHECK(true);
}

void test_toast_expires_and_queue_limit() {
  Engine e(3); Ui ui(e); Canvas cv; RadioInfo ri;
  ui.render(cv, 0, 1700000000, ri);
  uint16_t base = cv.get(60, 30);
  for (int i = 0; i < 10; i++) ui.toast(EventKind::Milestone, "msg " + std::to_string(i), 1000);
  ui.render(cv, 1500, 1700000000, ri);
  CHECK(cv.get(60, 30) != base || cv.get(8, 20) != col::bg);                // banner visible
  ui.render(cv, 20000, 1700000000, ri);                                     // long after: gone
  CHECK(cv.get(60, 30) == base);
}


static int connectLoopback(int port) {
  int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in a; std::memset(&a, 0, sizeof a);
  a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons(static_cast<uint16_t>(port));
  if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { ::close(fd); return -1; }
  ::fcntl(fd, F_SETFL, O_NONBLOCK);
  return fd;
}
// Pump the server while reading from the client until `want` bytes arrive (or give up).
static std::vector<uint8_t> readFrom(Mirror& m, int fd, size_t want) {
  std::vector<uint8_t> got;
  for (int i = 0; i < 2000 && got.size() < want; i++) {
    m.pump();
    uint8_t b[65536];
    ssize_t n = ::recv(fd, b, sizeof b, 0);
    if (n > 0) got.insert(got.end(), b, b + n);
    else ::usleep(1000);
  }
  return got;
}

void test_mirror_streams_frames_and_takes_keys() {
  Mirror m;
  CHECK(!m.running());
  CHECK(m.start(0) && m.running() && m.port() > 0);
  Canvas cv; cv.text(10, 10, "hello", col::accent, Font::Big);
  m.publish(cv); m.pump();                                              // nobody connected: nothing queued, no crash
  int fd = connectLoopback(m.port());
  CHECK(fd >= 0);
  for (int i = 0; i < 50 && !m.hasClient(); i++) { m.pump(); ::usleep(1000); }
  CHECK(m.hasClient());
  m.publish(cv);
  const size_t frameLen = 4 + kW * kH * 3;
  auto f = readFrom(m, fd, frameLen);
  CHECK(f.size() == frameLen && f[0] == 'C' && f[1] == 'Z' && f[2] == 'F' && f[3] == 'R');
  bool same = f.size() == frameLen;                                      // pixels match the canvas (RGB565 -> RGB888)
  for (int i = 0; same && i < kW * kH; i += 97) { int r, g, b; unpack(cv.data()[i], r, g, b); same = f[4 + i * 3] == r && f[5 + i * 3] == g && f[6 + i * 3] == b; }
  CHECK(same);

  m.publish(cv);                                                         // unchanged picture: no second frame
  auto none = readFrom(m, fd, 1);
  CHECK(none.empty());
  cv.text(10, 40, "changed", col::good); m.publish(cv);
  CHECK(readFrom(m, fd, frameLen).size() == frameLen);

  const char keys[] = {'z', 'c', 'f', 'x', '3', 'q', '?', '\n', 27, 'm'};   // '?' is ignored
  ::send(fd, keys, sizeof keys, 0);
  std::vector<Key> got;
  for (int i = 0; i < 200 && got.size() < 9; i++) { m.pump(); auto k = m.takeKeys(); got.insert(got.end(), k.begin(), k.end()); ::usleep(1000); }
  std::vector<Key> want = {Key::Left, Key::Right, Key::Up, Key::Down, Key::N3, Key::Q, Key::Enter, Key::Esc, Key::M};
  CHECK(got == want);
  CHECK(m.takeKeys().empty());

  uint8_t junk[300]; for (size_t i = 0; i < sizeof junk; i++) junk[i] = static_cast<uint8_t>(i * 7);
  ::send(fd, junk, sizeof junk, 0);                                      // garbage: bounded queue, no crash
  for (int i = 0; i < 50; i++) { m.pump(); ::usleep(500); }
  CHECK(m.takeKeys().size() <= 64);

  ::close(fd);                                                           // viewer disconnects: server notices and keeps running
  for (int i = 0; i < 100 && m.hasClient(); i++) { m.pump(); ::usleep(1000); }
  CHECK(!m.hasClient() && m.running());

  int fd2 = connectLoopback(m.port());                                   // a new viewer gets the current picture immediately
  for (int i = 0; i < 50 && !m.hasClient(); i++) { m.pump(); ::usleep(1000); }
  m.publish(cv);
  CHECK(readFrom(m, fd2, frameLen).size() == frameLen);
  int fd3 = connectLoopback(m.port());                                   // a second viewer replaces the first
  for (int i = 0; i < 50; i++) { m.pump(); ::usleep(1000); }
  cv.text(10, 80, "again", col::warn); m.publish(cv);
  CHECK(readFrom(m, fd3, frameLen).size() == frameLen);
  ::close(fd2); ::close(fd3);
  m.stop(); CHECK(!m.running() && !m.hasClient());
  Mirror busy; CHECK(busy.start(0)); Mirror clash; CHECK(!clash.start(busy.port()) && !clash.error().empty());   // port in use: reported, not fatal
  CHECK(Mirror::keyFromByte('Z') == Key::None && Mirror::keyFromByte(0) == Key::None);
}

void test_config_mirror() {
  AppConfig c; std::string err;
  CHECK(!c.mirror && c.mirrorPort == 47890);
  CHECK(parseAppConfig("mirror = 1\nmirror_port = 50000\n", c, err) && c.mirror && c.mirrorPort == 50000);
  CHECK(!parseAppConfig("mirror_port = 80\n", c, err));
}

int main() {
  test_pre_singularity_joins_collective();
  test_code_helpers_and_sealing();
  test_benefit_codes();
  test_unlock_and_attestation();
  test_code_screen_and_script_scene();
  test_clean_name_rename_and_reset();
  test_ui_naming_and_reset_flow();
  test_scene_animates_stays_inside_and_is_deterministic();
  test_keyboard_text_mapping();
  test_ui_small_screen_keeps_tab_bar();
  RUN(test_tones);
  RUN(test_config);
  RUN(test_key_mapping);
  RUN(test_formatting);
  RUN(test_ui_navigation_and_quit);
  RUN(test_ui_rendering_never_crashes_and_draws);
  RUN(test_toast_expires_and_queue_limit);
  RUN(test_mirror_streams_frames_and_takes_keys);
  RUN(test_config_mirror);
  std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
