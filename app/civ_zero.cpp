// Civilization for the M5Stack CardputerZero: an autonomous civilization that grows from the Stone Age,
// meets other devices over LoRa (Cap LoRa-1262) and Bluetooth LE, trades, allies and defends.
#include <signal.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include "../radio/ble_hci.h"
#include "../radio/gps.h"
#include "../radio/radio_manager.h"
#include "../radio/serial_port.h"
#include "../radio/sx1262.h"
#include "../radio/sx1262_linux.h"
#include "config.h"
#include "mirror.h"
#include "platform_linux.h"
#include "ui.h"

using namespace cz;

static volatile sig_atomic_t g_stop = 0;
static void onSignal(int) { g_stop = 1; }

struct AlertQueue : IAlertSink {
  std::vector<Event> q;
  void notify(const Event& e) override { q.push_back(e); }
};

struct Args {
  std::string config, data, ppm;
  bool mirror = false;
  bool noFb = false, noKeys = false, noRadio = false, noGps = false, noSound = false;
  int seconds = 0;                 // >0: run this long then exit (testing)
  int tickSeconds = 0;             // override
};

static bool parseArgs(int argc, char** argv, Args& a) {
  for (int i = 1; i < argc; i++) {
    std::string s = argv[i];
    auto next = [&](std::string& out) { if (i + 1 >= argc) return false; out = argv[++i]; return true; };
    std::string v;
    if (s == "--config" && next(v)) a.config = v;
    else if (s == "--data" && next(v)) a.data = v;
    else if (s == "--ppm" && next(v)) a.ppm = v;
    else if (s == "--seconds" && next(v)) a.seconds = std::atoi(v.c_str());
    else if (s == "--tick-seconds" && next(v)) a.tickSeconds = std::atoi(v.c_str());
    else if (s == "--mirror") a.mirror = true;
    else if (s == "--no-fb") a.noFb = true;
    else if (s == "--no-keys") a.noKeys = true;
    else if (s == "--no-radio") a.noRadio = true;
    else if (s == "--no-gps") a.noGps = true;
    else if (s == "--no-sound") a.noSound = true;
    else if (s == "--version") { std::printf("civ-zero 0.1.0\n"); std::exit(0); }
    else {
      std::fprintf(stderr, "usage: civ-zero [--config F] [--data DIR] [--tick-seconds N] [--no-radio] [--no-gps] [--no-sound]\n"
                           "                [--mirror] [--no-fb] [--no-keys] [--seconds N] [--ppm FILE] [--version]\n");
      return false;
    }
  }
  return true;
}

static uint32_t randomSeed() {
  uint32_t s = 0;
  FILE* f = std::fopen("/dev/urandom", "rb");
  if (f) { if (std::fread(&s, 1, sizeof s, f) != sizeof s) s = 0; std::fclose(f); }
  return s ? s : (wallSeconds() ^ (static_cast<uint32_t>(::getpid()) << 16) ^ 0x9E3779B9u);
}

static uint32_t readLastRun(const std::string& path) {
  std::ifstream f(path);
  unsigned long v = 0;
  f >> v;
  return static_cast<uint32_t>(v);
}
static void writeLastRun(const std::string& path, uint32_t t) {
  std::ofstream f(path, std::ios::trunc);
  f << t << "\n";
}

int main(int argc, char** argv) {
  Args args;
  if (!parseArgs(argc, argv, args)) return 2;

  // ---- settings
  std::string home = homeDir();
  AppConfig cfg;
  std::string cfgPath = args.config.empty() ? home + "/.config/civ-zero/civ-zero.conf" : args.config, err;
  if (!loadAppConfig(cfgPath, cfg, err)) { std::fprintf(stderr, "config %s: %s\n", cfgPath.c_str(), err.c_str()); return 2; }
  Sx1262Pins pins; Sx1262Config sx;
  if (!loadPinConfig(cfgPath, pins, sx, err, false)) { std::fprintf(stderr, "config %s: %s\n", cfgPath.c_str(), err.c_str()); return 2; }
  if (args.tickSeconds > 0) cfg.secondsPerTick = static_cast<uint32_t>(args.tickSeconds);
  if (args.noSound) cfg.sound = false;
  std::string dataDir = !args.data.empty() ? args.data : !cfg.dataDir.empty() ? cfg.dataDir : home + "/.local/share/civ-zero";
  if (!makeDirs(dataDir)) { std::fprintf(stderr, "cannot create %s\n", dataDir.c_str()); return 2; }
  const std::string savePath = dataDir + "/save.bin", lastRunPath = dataDir + "/lastrun", updatePath = dataDir + "/update.czpack";

  // ---- game state
  Engine eng(randomSeed());
  AlertQueue alerts;
  bool loaded = eng.loadFile(savePath);
  eng.log.sink = &alerts;
  UpdateResult ur = eng.loadStoredUpdate(updatePath);
  (void)ur;
  uint32_t wall = wallSeconds(), lastRun = readLastRun(lastRunPath);
  if (loaded && lastRun && wall > lastRun) eng.catchUp(wall - lastRun, cfg.secondsPerTick);
  if (!loaded) eng.log.emitf(EventKind::Info, "A new people awaken in the Stone Age: %s", eng.civ.name.c_str());
  alerts.q.clear();                                   // nothing from start-up should beep
  const bool firstRun = !loaded;

  // ---- radios
  RadioPolicy policy; policy.mode = cfg.mode;
  RadioManager mgr(policy);
  LinuxSx1262Bus bus(pins);
  Sx1262Radio lora(bus, sx);
  HciSocketTransport hciT(0);
  BleRadio ble(hciT);
  if (!args.noRadio) { if (cfg.useLora) mgr.add(&lora); if (cfg.useBle) mgr.add(&ble); }
  PosixSerialPort gpsPort(cfg.gpsDevice, 115200);
  NmeaParser gps;
  bool gpsOn = !args.noGps && cfg.useGps && gpsPort.exists() && gpsPort.open();
  uint32_t gpsLastByteMs = 0;

  // ---- device I/O
  Framebuffer fb; Keyboard kb;
  std::string ioNote;
  if (!args.noFb && !fb.open()) { std::fprintf(stderr, "display: %s\n", fb.error().c_str()); return 1; }
  if (!args.noKeys && !kb.open()) ioNote = kb.error();
  Speaker spk(cfg.audioDevice);

  Mirror mirror;
  if (args.mirror || cfg.mirror) { if (!mirror.start(cfg.mirrorPort)) ioNote += (ioNote.empty() ? "" : "  ") + mirror.error(); }

  signal(SIGINT, onSignal); signal(SIGTERM, onSignal); signal(SIGHUP, onSignal);

  Ui ui(eng);
  ui.settings.sound = cfg.sound;
  ui.settings.volume = cfg.volume;
  if (firstRun && !args.noKeys && (kb.isOpen() || args.mirror || cfg.mirror)) ui.promptName(true, true);   // new game: choose a name
  Canvas canvas;

  const uint32_t tickMs = cfg.secondsPerTick * 1000u;
  uint32_t start = monotonicMs(), lastMs = start, tickAcc = 0, lastPoll = 0, lastDraw = 0, lastSave = start;
  bool quit = false;

  while (!quit && !g_stop) {
    uint32_t now = monotonicMs();
    wall = wallSeconds();
    tickAcc += now - lastMs; lastMs = now;
    for (int i = 0; tickAcc >= tickMs && i < 10; i++) { eng.tick(); tickAcc -= tickMs; }
    if (tickAcc > 10 * tickMs) tickAcc = 0;

    // radios <-> game
    mgr.service(now);
    for (auto& f : mgr.takeReceived()) eng.onPacket(f.data(), f.size(), wall);
    if (now - lastPoll >= 1000) { eng.poll(wall); lastPoll = now; }
    for (auto& f : eng.takeOutbox()) mgr.send(f, now);

    if (gpsOn) {
      uint8_t b[256]; int n;
      while ((n = gpsPort.read(b, sizeof b)) > 0) { gps.feed(b, static_cast<size_t>(n), now); gpsLastByteMs = now; }
      if (n < 0) gpsOn = false;
    }

    // alerts: sound + banner (vibration was removed by design)
    for (const Event& e : alerts.q) {
      ui.toast(e.kind, e.text, now);
      if (ui.settings.sound) spk.play(e.kind, ui.settings.volume);
    }
    alerts.q.clear();
    spk.reap();

    mirror.pump();
    auto feed = [&](const KeyEvent& ev) {
      if (ui.textMode() && ev.ch) ui.handleChar(ev.ch);
      else if (ui.handleKey(ev.key) == UiAction::Quit) quit = true;
    };
    for (const KeyEvent& ev : kb.poll()) feed(ev);
    for (const KeyEvent& ev : mirror.takeEvents()) feed(ev);
    if (ui.takeSaveRequest()) { eng.saveFile(savePath); writeLastRun(lastRunPath, wall); alerts.q.clear(); }

    if (now - lastDraw >= 100) {
      lastDraw = now;
      RadioInfo ri;
      ri.status = mgr.status(); ri.lora = mgr.active(RadioKind::Lora); ri.ble = mgr.active(RadioKind::Ble);
      ri.droppedFrames = mgr.dropped();
      ri.gpsAlive = gpsOn && now - gpsLastByteMs < 5000;
      ri.gpsFix = ri.gpsAlive && gps.fix().valid; ri.lat = gps.fix().lat; ri.lon = gps.fix().lon; ri.sats = gps.fix().sats;
      if (!args.noRadio) {
        if (cfg.useBle && !ri.ble && !hciT.error().empty()) ri.note = "Bluetooth: " + hciT.error();
        else if (cfg.useLora && !ri.lora && !lora.lastError().empty()) ri.note = "LoRa: " + lora.lastError();
      }
      if (!ioNote.empty()) ri.note += (ri.note.empty() ? "" : "  ") + ioNote;
      ui.render(canvas, now, wall, ri);
      fb.present(canvas);
      mirror.publish(canvas);
    }

    if (now - lastSave >= 60000) { eng.saveFile(savePath); writeLastRun(lastRunPath, wall); lastSave = now; }
    if (args.seconds > 0 && now - start >= static_cast<uint32_t>(args.seconds) * 1000u) break;
    ::usleep(25000);
  }

  // ---- shutdown
  if (!args.ppm.empty()) canvas.savePpm(args.ppm);
  eng.saveFile(savePath);
  writeLastRun(lastRunPath, wallSeconds());
  lora.close(); ble.close(); bus.powerOff();
  kb.close();
  return 0;
}
