// Renders every UI screen of a simulated game to PPM files (for checking layout without a device).
#include <cstdio>
#include <cstdlib>
#include "../app/ui.h"
using namespace cz;
int main(int argc, char** argv) {
  std::string dir = argc > 1 ? argv[1] : ".";
  Engine a(11), b(22), c3(33);
  uint32_t now = 1700000000;
  auto pump = [&](Engine& from, Engine& to) { for (auto& f : from.takeOutbox()) to.onPacket(f.data(), f.size(), now); };
  for (int i = 0; i < 4000; i++) {
    a.tick(); b.tick(); c3.tick();
    for (int s = 0; s < 3; s++) { now += 20; a.poll(now); b.poll(now); c3.poll(now); pump(a, b); pump(b, a); pump(a, c3); pump(c3, a); pump(b, c3); pump(c3, b); }
  }
  Ui ui(a);
  Canvas cv(argc > 3 ? std::atoi(argv[2]) : kW, argc > 3 ? std::atoi(argv[3]) : kH);
  RadioInfo r; r.status = "LoRa + Bluetooth"; r.lora = r.ble = true; r.gpsAlive = true; r.sats = 0; r.note = "";
  const char* names[] = {"civ", "peers", "log", "radio"};
  for (int t = 0; t < 4; t++) { ui.tab = t; ui.render(cv, 1000, now, r); cv.savePpm(dir + "/shot_" + names[t] + ".ppm"); }
  ui.tab = 0; ui.toast(EventKind::Discovery, "Discovered a new civilization: Kaleth, a Proud people of the Bronze Age!", 0); ui.render(cv, 1000, now, r); cv.savePpm(dir + "/shot_toast.ppm");
  ui.tab = 3; ui.handleKey(Key::R); ui.render(cv, 1000, now, r); cv.savePpm(dir + "/shot_reset.ppm");
  ui.handleKey(Key::Enter); for (char ch : std::string("gary")) ui.handleChar(ch); ui.render(cv, 1000, now, r); cv.savePpm(dir + "/shot_name.ppm");
  ui.handleKey(Key::Esc); ui.tab = 0;
  ui.handleKey(Key::Esc); ui.render(cv, 9000, now, r); cv.savePpm(dir + "/shot_quit.ppm");
  std::printf("era=%s pop=%d peers=%zu events=%zu\n", eraName(a.civ.eraIdx()), a.civ.pop(), a.dip.peers.size(), a.log.events.size());
}
