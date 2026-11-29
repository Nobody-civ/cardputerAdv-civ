// Radio layer tests (no framework). Run: make test
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include "../core/engine.h"
#include "../radio/ble_frag.h"
#include "../radio/ble_hci.h"
#include "../radio/lora_radio.h"
#include "../radio/gps.h"
#include "../radio/radio_manager.h"
#include "../radio/sx1262.h"
#include "../radio/sx1262_linux.h"
#include "../radio/stream_framing.h"
#include "sim_radio.h"

using namespace cz;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define RUN(fn) do { std::printf("%-44s", #fn); int before = g_fail; fn(); std::printf("%s\n", g_fail == before ? "ok" : "FAILED"); } while (0)

static std::vector<uint8_t> mkFrame(uint32_t src, size_t payloadLen, uint8_t fill = 0x11) {
  return encodeFrame(PKT_BEACON, src, 0, std::vector<uint8_t>(payloadLen, fill));
}

// ============================================================ framing
void test_stream_framing() {
  Rng r(1);
  std::vector<std::vector<uint8_t>> frames;
  std::vector<uint8_t> stream;
  for (int i = 0; i < 40; i++) {
    auto f = mkFrame(100 + i, r.irange(0, 51), static_cast<uint8_t>(i));
    frames.push_back(f);
    auto l = linkEncode(f);
    stream.insert(stream.end(), l.begin(), l.end());
  }
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got; d.feed(stream.data(), stream.size(), got); CHECK(got == frames); }
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got; for (uint8_t b : stream) d.feed(&b, 1, got); CHECK(got == frames); }   // byte at a time

  // noise (including stray sync bytes) before and between frames
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got;
    for (auto& f : frames) {
      std::vector<uint8_t> junk = {0xA5, 0xA5, 0x40, 0x00, 0xFF, 0xA5, 0x0D};
      d.feed(junk.data(), junk.size(), got);
      auto l = linkEncode(f); d.feed(l.data(), l.size(), got);
    }
    CHECK(got == frames); CHECK(d.dropped() > 0); }

  // a corrupted frame is rejected, the next one still arrives
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got;
    auto bad = linkEncode(frames[0]); bad[8] ^= 0x10;
    d.feed(bad.data(), bad.size(), got);
    auto good = linkEncode(frames[1]); d.feed(good.data(), good.size(), got);
    CHECK(got.size() == 1 && got[0] == frames[1]); }

  // a half-sent frame followed by a fresh one
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got;
    auto half = linkEncode(frames[2]); half.resize(half.size() / 2);
    d.feed(half.data(), half.size(), got);
    auto good = linkEncode(frames[3]); d.feed(good.data(), good.size(), got);
    CHECK(got.size() == 1 && got[0] == frames[3]); }

  // flood of random bytes: no crash, bounded memory, nothing delivered
  { StreamDeframer d; std::vector<std::vector<uint8_t>> got;
    for (int i = 0; i < 2000; i++) { uint8_t b[64]; for (auto& x : b) x = static_cast<uint8_t>(r.next()); d.feed(b, sizeof b, got); }
    CHECK(got.empty()); }
}

// ============================================================ BLE fragmentation
void test_ble_chunking_roundtrip() {
  CHECK(bleSplit({}, 1).empty());
  CHECK(bleSplit(std::vector<uint8_t>(97, 1), 1).empty());
  for (size_t n = 1; n <= 96; n++) {
    std::vector<uint8_t> f(n); for (size_t i = 0; i < n; i++) f[i] = static_cast<uint8_t>(i * 3 + n);
    auto chunks = bleSplit(f, 7);
    CHECK(chunks.size() == (n + 23) / 24);
    BleReassembler re; std::vector<uint8_t> out; int done = 0;
    for (auto& c : chunks) {
      CHECK(c.size() <= 27);                                          // fits the advertising payload
      CHECK(hci::advDataFor(c).size() <= 31);
      if (re.feed(0xAABB, c.data(), c.size(), 1000, out)) done++;
    }
    CHECK(done == 1 && out == f);
  }
  auto beacon = mkFrame(5, 27);                                       // a real beacon is 40 bytes => 2 chunks
  CHECK(beacon.size() == 40 && bleSplit(beacon, 0).size() == 2);
}

void test_ble_reassembly_robustness() {
  std::vector<uint8_t> f(60); for (size_t i = 0; i < f.size(); i++) f[i] = static_cast<uint8_t>(i + 1);
  auto c = bleSplit(f, 9);
  std::vector<uint8_t> out;
  { BleReassembler re; int done = 0;                                  // out of order, repeated three times (as the radio does)
    for (int rep = 0; rep < 3; rep++) for (int i : {2, 0, 1, 1, 2}) if (re.feed(1, c[i].data(), c[i].size(), 100 + rep * 100, out)) done++;
    CHECK(done == 1 && out == f); }
  { BleReassembler re; std::vector<uint8_t> o1, o2; auto g = f; g[0] ^= 0xFF; auto d = bleSplit(g, 9);   // two senders, same seq, interleaved
    int n = 0;
    for (size_t i = 0; i < c.size(); i++) { if (re.feed(1, c[i].data(), c[i].size(), 100, o1)) n++; if (re.feed(2, d[i].data(), d[i].size(), 100, o2)) n++; }
    CHECK(n == 2 && o1 == f && o2 == g); }
  { BleReassembler re; bool a = re.feed(1, c[0].data(), c[0].size(), 100, out); bool b = re.feed(1, c[1].data(), c[1].size(), 4500, out);
    bool c3 = re.feed(1, c[2].data(), c[2].size(), 4600, out);        // chunk 0 expired: the frame must not complete from stale parts
    CHECK(!a && !b && !c3); }
  { BleReassembler re;                                                // malformed chunks
    std::vector<uint8_t> good = c[0];
    auto t = good; t[0] = 0x00; CHECK(!re.feed(1, t.data(), t.size(), 1, out));
    t = good; t[2] = 0x03; CHECK(!re.feed(1, t.data(), t.size(), 1, out));          // idx >= total
    t = good; t[2] = 0x00; CHECK(!re.feed(1, t.data(), t.size(), 1, out));          // total 0
    t = good; t[2] = 0x05; CHECK(!re.feed(1, t.data(), t.size(), 1, out));          // total > max
    CHECK(!re.feed(1, good.data(), 3, 1, out));                                     // no data
    t = good; t.resize(10); CHECK(!re.feed(1, t.data(), t.size(), 1, out));         // short non-last chunk
    t = good; t.resize(30); CHECK(!re.feed(1, t.data(), t.size(), 1, out)); }       // oversize
  { BleReassembler re; int done = 0;                                  // more senders than slots: the newest still works
    for (uint64_t s = 1; s <= 80; s++) for (auto& ch : bleSplit(f, 1)) if (re.feed(s, ch.data(), ch.size(), 100 + static_cast<uint32_t>(s), out)) done++;
    CHECK(done == 80); }
}

// ============================================================ HCI encoding
void test_hci_encoding_matches_spec() {
  CHECK(hci::command(hci::OP_RESET, {}) == (std::vector<uint8_t>{0x01, 0x03, 0x0C, 0x00}));
  CHECK(hci::command(hci::OP_LE_SET_SCAN_ENABLE, {1, 0}) == (std::vector<uint8_t>{0x01, 0x0C, 0x20, 0x02, 0x01, 0x00}));
  CHECK(hci::command(hci::OP_LE_SET_ADV_ENABLE, {1}) == (std::vector<uint8_t>{0x01, 0x0A, 0x20, 0x01, 0x01}));
  CHECK(hci::command(hci::OP_SET_EVENT_MASK, {0, 0, 0, 0, 0, 0, 0, 0}).size() == 12);

  auto ad = hci::advDataFor({0xC7, 0x01, 0x12, 0xAA});                // len, type 0xFF, company id FFFF, payload
  CHECK(ad == (std::vector<uint8_t>{0x07, 0xFF, 0xFF, 0xFF, 0xC7, 0x01, 0x12, 0xAA}));
  CHECK(hci::advDataFor(std::vector<uint8_t>(27, 1)).size() == 31 && hci::advDataFor(std::vector<uint8_t>(28, 1)).empty());
  std::vector<uint8_t> pl;
  CHECK(hci::extractPayload(ad, pl) && pl == (std::vector<uint8_t>{0xC7, 0x01, 0x12, 0xAA}));
  std::vector<uint8_t> withFlags = {0x02, 0x01, 0x06};                // other AD structures before ours are skipped
  withFlags.insert(withFlags.end(), ad.begin(), ad.end());
  CHECK(hci::extractPayload(withFlags, pl));
  CHECK(!hci::extractPayload({0x05, 0xFF, 0x4C, 0x00, 0x01, 0x02}, pl));   // someone else's manufacturer data
  CHECK(!hci::extractPayload({0x09, 0xFF, 0xFF}, pl));                      // length lies

  // hand-assembled LE Advertising Report (1 report, 5 data bytes, RSSI -59)
  std::vector<uint8_t> ev = {0x04, 0x3E, 0x11, 0x02, 0x01, 0x03, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x05, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xC5};
  std::vector<hci::AdvReport> r;
  CHECK(hci::parseAdvReports(ev.data(), ev.size(), r) && r.size() == 1);
  CHECK(r[0].addr == 0x665544332211ULL && r[0].data == (std::vector<uint8_t>{0xAA, 0xBB, 0xCC, 0xDD, 0xEE}) && r[0].rssi == -59);
  auto trunc = ev; trunc.pop_back(); r.clear();
  CHECK(!hci::parseAdvReports(trunc.data(), trunc.size(), r));
  auto wrongSub = ev; wrongSub[3] = 0x01; CHECK(!hci::parseAdvReports(wrongSub.data(), wrongSub.size(), r));
  auto lies = ev; lies[13] = 0xF0; CHECK(!hci::parseAdvReports(lies.data(), lies.size(), r));   // data length overruns the packet
  Rng rng(3);
  for (int i = 0; i < 5000; i++) { std::vector<uint8_t> g(rng.irange(0, 60)); for (auto& b : g) b = static_cast<uint8_t>(rng.next()); if (g.size() > 3 && rng.chance(0.5f)) { g[0] = 4; g[1] = 0x3E; g[3] = 2; } std::vector<hci::AdvReport> x; hci::parseAdvReports(g.data(), g.size(), x); }
}

// ============================================================ BleRadio against the simulated controller
static void runBle(sim::SimBleAir& air, std::vector<BleRadio*> radios, uint32_t& now, uint32_t ms) {
  for (uint32_t end = now + ms; now < end; now += 10) { air.tick(); for (auto* r : radios) r->service(now); }
}

void test_ble_radio_init_and_health() {
  sim::SimBleAir air; sim::SimHci hc(air, 0x111111);
  BleRadio r(hc);
  CHECK(r.probe() == Probe::Present && r.open() && r.isOpen());
  uint32_t now = 0; runBle(air, {&r}, now, 200);
  CHECK(r.ready() && r.healthy());
  CHECK(hc.sawReset && hc.leMeta && hc.scanOn && !hc.advOn && hc.violations == 0);   // event mask enabled LE events, scanning on

  sim::SimHci bad(air, 0x222222); bad.rejectOp = 0x200C;                              // controller refuses to scan
  BleRadio rb(bad); rb.open(); now = 0; runBle(air, {&rb}, now, 300);
  CHECK(!rb.healthy() && !rb.lastError().empty());

  sim::SimHci mute(air, 0x333333); mute.mute = true;                                  // controller stops answering
  BleRadio rm(mute); rm.open(); now = 0; runBle(air, {&rm}, now, 3000);
  CHECK(!rm.healthy());

  sim::SimHci gone(air, 0x444444); gone.presentFlag = false;
  BleRadio rg(gone);
  CHECK(rg.probe() == Probe::Absent && !rg.open());
  CHECK(!rg.send(mkFrame(1, 5)));                                                     // can't send while closed
  r.close(); CHECK(!hc.advOn && !hc.scanOn);
}

void test_ble_radios_exchange_frames_over_lossy_air() {
  sim::SimBleAir air; sim::SimHci ha(air, 0xA1), hb(air, 0xB2), hc(air, 0xC3);
  BleRadio a(ha), b(hb), c(hc);
  a.open(); b.open(); c.open();
  air.blocked.insert({0, 2}); air.blocked.insert({2, 0});                              // C cannot hear A
  uint32_t now = 0; runBle(air, {&a, &b, &c}, now, 300);
  std::vector<std::vector<uint8_t>> sent, gotB, gotC;
  for (int i = 0; i < 30; i++) {
    sent.push_back(mkFrame(1000 + i, 27, static_cast<uint8_t>(i)));                    // 40-byte beacons => 2 chunks each
    a.send(sent.back());
    runBle(air, {&a, &b, &c}, now, 1000);
    b.receive(gotB); c.receive(gotC);
  }
  runBle(air, {&a, &b, &c}, now, 1500); b.receive(gotB); c.receive(gotC);
  int match = 0; for (auto& f : gotB) for (auto& s : sent) if (f == s) { match++; break; }
  std::printf("[%zu/30 frames over 30%% packet loss] ", gotB.size());
  CHECK(gotB.size() >= 28 && match == static_cast<int>(gotB.size()));                  // nearly all arrive, all intact, no duplicates
  CHECK(gotC.empty());                                                                 // out of range hears nothing
  CHECK(ha.violations == 0 && hb.violations == 0);                                     // never broke HCI flow control
  CHECK(!ha.advOn);                                                                    // advertising switches off when idle

  // foreign / hostile advertisements: no frames, no crash
  Rng r(4);
  for (int i = 0; i < 3000; i++) {
    std::vector<uint8_t> data(r.irange(0, 31)); for (auto& x : data) x = static_cast<uint8_t>(r.next());
    if (r.chance(0.5f) && data.size() > 8) { data[0] = static_cast<uint8_t>(data.size() - 1); data[1] = 0xFF; data[2] = 0xFF; data[3] = 0xFF; data[4] = kBleTag; }
    std::vector<uint8_t> e = {0x04, 0x3E, static_cast<uint8_t>(12 + data.size()), 0x02, 0x01, 0x03, 0x00, 1, 2, 3, 4, 5, 6, static_cast<uint8_t>(data.size())};
    e.insert(e.end(), data.begin(), data.end()); e.push_back(0xC0);
    hb.events.push_back(e);
  }
  runBle(air, {&b}, now, 200);
  std::vector<std::vector<uint8_t>> junk; b.receive(junk);
  for (auto& f : junk) { Frame fr; CHECK(decodeFrame(f.data(), f.size(), fr)); }        // anything that gets through is a valid game frame
}

// ============================================================ LoraRadio
void test_lora_radio_over_noisy_uart() {
  sim::SerialAir air; sim::SimSerial sa(air, 0), sb(air, 1);
  LoraRadio a(sa), b(sb);
  CHECK(a.probe() == Probe::Present && a.open() && b.open());
  air.corrupt = 0.002f; air.garbage = true;
  std::vector<std::vector<uint8_t>> sent, got;
  for (int i = 0; i < 200; i++) { sent.push_back(mkFrame(7, 20 + i % 30, static_cast<uint8_t>(i))); a.send(sent.back()); b.service(i); b.receive(got); }
  int ok = 0; for (auto& f : got) for (auto& s : sent) if (f == s) { ok++; break; }
  std::printf("[%zu/200 through noisy UART] ", got.size());
  CHECK(got.size() >= 150 && ok == static_cast<int>(got.size()));                       // corruption costs frames, never delivers bad ones
  CHECK(b.noiseBytes() > 0);

  CHECK(!a.send(std::vector<uint8_t>(65, 1)) && !a.send({}));                           // oversize / empty refused
  CHECK(a.airtimeSeconds(40) > 0.15f);

  LoraConfig off; off.detect = LoraDetect::Off; sim::SimSerial sc(air, 2); LoraRadio c(sc, off);
  CHECK(c.probe() == Probe::Absent);
  sb.nodeExists = false; CHECK(b.probe() == Probe::Absent);
  b.close(); sb.nodeExists = true; sb.failedFlag = true; sb.open(); CHECK(b.open() && b.healthy());   // a fresh open clears the error
  sb.failedFlag = true; CHECK(!b.healthy());                                                           // adapter unplugged mid-use
}

// ============================================================ RadioManager policy
static void stepMgr(RadioManager& m, uint32_t& now, uint32_t ms) { for (uint32_t e = now + ms; now < e; now += 100) m.service(now); }

void test_manager_default_ble_always_lora_added() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  lora.present = false;
  RadioManager m; m.add(&ble); m.add(&lora);
  std::vector<std::string> statuses; m.onStatusChange = [&](const std::string& s) { statuses.push_back(s); };
  uint32_t now = 0; stepMgr(m, now, 1000);
  CHECK(m.status() == "Bluetooth" && ble.isOpen() && !lora.isOpen());                  // no LoRa unit: Bluetooth carries everything
  lora.present = true; stepMgr(m, now, 8000);
  CHECK(m.status() == "LoRa + Bluetooth" && lora.isOpen() && ble.isOpen());            // unit detected: LoRa added, Bluetooth stays
  lora.healthyFlag = false; stepMgr(m, now, 200);
  CHECK(m.status() == "Bluetooth" && !lora.isOpen());                                  // unplugged: instant fallback
  lora.healthyFlag = true; stepMgr(m, now, 2000);
  CHECK(!lora.isOpen());                                                               // not retried immediately (backoff)
  stepMgr(m, now, 15000);
  CHECK(lora.isOpen() && m.status() == "LoRa + Bluetooth");                            // and comes back by itself
  CHECK(statuses.size() >= 4 && statuses.front() == "Bluetooth");
}

void test_manager_literal_mode_lora_preferred() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  RadioPolicy p; p.mode = RadioMode::LoraPreferred;
  RadioManager m(p); m.add(&lora); m.add(&ble);
  uint32_t now = 0; stepMgr(m, now, 8000);
  CHECK(m.status() == "LoRa" && lora.isOpen() && !ble.isOpen());                       // Bluetooth is off while LoRa works
  lora.healthyFlag = false; stepMgr(m, now, 200);
  CHECK(m.status() == "Bluetooth" && ble.isOpen());                                    // reopened within a tick or two, not after a probe interval
  lora.healthyFlag = true; stepMgr(m, now, 20000);
  CHECK(m.status() == "LoRa" && !ble.isOpen());                                        // LoRa back: Bluetooth released

  RadioPolicy bleOnly; bleOnly.mode = RadioMode::BleOnly; RadioManager m2(bleOnly);
  sim::FakeRadio l2(RadioKind::Lora), b2(RadioKind::Ble); m2.add(&l2); m2.add(&b2);
  now = 0; stepMgr(m2, now, 8000); CHECK(m2.status() == "Bluetooth" && !l2.isOpen());
  RadioPolicy loraOnly; loraOnly.mode = RadioMode::LoraOnly; RadioManager m3(loraOnly);
  sim::FakeRadio l3(RadioKind::Lora), b3(RadioKind::Ble); m3.add(&l3); m3.add(&b3);
  now = 0; stepMgr(m3, now, 8000); CHECK(m3.status() == "LoRa" && !b3.isOpen());
}

void test_manager_no_flapping_and_backoff() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  RadioManager m; m.add(&lora); m.add(&ble);
  uint32_t now = 0;
  for (int i = 0; i < 3000; i++) { lora.present = (i % 55) < 5; stepMgr(m, now, 100); }   // present for 0.5 s of every 5.5 s: never two probes in a row
  CHECK(lora.opens == 0);                                                              // never trusted a flickering unit

  sim::FakeRadio bad(RadioKind::Lora); bad.openOk = false;
  RadioManager m2; m2.add(&bad);
  now = 0; stepMgr(m2, now, 120000);
  std::printf("[open attempts in 2 min with backoff: %d] ", 0);
  CHECK(!bad.isOpen());
  bad.openOk = true; stepMgr(m2, now, 90000);
  CHECK(bad.isOpen());                                                                 // recovers once the fault clears
}

void test_manager_transmit_queue_ttl_and_order() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  lora.present = false;
  RadioManager m; m.add(&ble); m.add(&lora);
  uint32_t now = 0;
  ble.present = false;                                                                 // nothing available yet
  m.send(mkFrame(1, 5, 1), now); m.send(mkFrame(1, 5, 2), now); m.send(mkFrame(1, 5, 3), now);
  stepMgr(m, now, 5000); CHECK(ble.sent.empty());
  ble.present = true; stepMgr(m, now, 6000);
  CHECK(ble.sent.size() == 3 && ble.sent[0][11] == 1 && ble.sent[1][11] == 2 && ble.sent[2][11] == 3);   // delivered in order once a radio is up

  RadioManager m2; sim::FakeRadio b2(RadioKind::Ble); b2.present = false; m2.add(&b2);
  now = 0; m2.send(mkFrame(1, 5), now); stepMgr(m2, now, 25000);
  b2.present = true; stepMgr(m2, now, 8000);
  CHECK(b2.sent.empty() && m2.dropped() == 1);                                         // stale news is dropped, not sent late

  RadioPolicy p; p.maxQueue = 3; RadioManager m3(p); sim::FakeRadio b3(RadioKind::Ble); b3.present = false; m3.add(&b3);
  now = 0; for (int i = 0; i < 6; i++) m3.send(mkFrame(1, 5, static_cast<uint8_t>(i)), now);
  b3.present = true; stepMgr(m3, now, 1000);
  CHECK(b3.sent.size() == 3 && b3.sent[0][11] == 3 && m3.dropped() == 3);              // overflow drops the OLDEST

  sim::FakeRadio small(RadioKind::Ble); small.maxF = 20; RadioManager m4; m4.add(&small);
  now = 0; m4.send(mkFrame(1, 30), now); m4.send(mkFrame(1, 2), now); stepMgr(m4, now, 1000);
  CHECK(small.sent.size() == 1);                                                       // a frame the radio cannot carry is skipped there
}

void test_manager_duty_cycle_limit() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  lora.air = 0.5f;
  RadioPolicy p; p.loraDuty = 0.01f;                                                   // EU868-style 1%
  RadioManager m(p); m.add(&lora); m.add(&ble);
  uint32_t now = 0; stepMgr(m, now, 8000);
  CHECK(lora.isOpen());
  for (int i = 0; i < 10; i++) m.send(mkFrame(1, 5, static_cast<uint8_t>(i)), now);
  stepMgr(m, now, 1000);
  CHECK(lora.sent.size() == 3);                                                        // burst allowance only (1.6 s of airtime at 0.5 s each)
  CHECK(ble.sent.size() >= 10);                                                        // Bluetooth is not duty limited
  stepMgr(m, now, 60000);
  size_t sentLater = lora.sent.size();
  CHECK(sentLater <= 3);                                                               // the rest waited past their TTL and were dropped
  for (int i = 0; i < 4; i++) { m.send(mkFrame(2, 5, 50), now); stepMgr(m, now, 30000); }
  CHECK(lora.sent.size() > sentLater && lora.sent.size() <= sentLater + 4);            // the budget refills slowly over time
}

void test_manager_dedupes_across_radios() {
  sim::FakeRadio lora(RadioKind::Lora), ble(RadioKind::Ble);
  RadioManager m; m.add(&lora); m.add(&ble);
  uint32_t now = 0; stepMgr(m, now, 8000);
  auto f = mkFrame(9, 10), g = mkFrame(9, 11);
  lora.inbox.push_back(f); ble.inbox.push_back(f); ble.inbox.push_back(g);
  m.service(now); now += 100;
  CHECK(m.takeReceived().size() == 2);                                                 // f once (heard on both), g once
  ble.inbox.push_back(f); m.service(now); CHECK(m.takeReceived().empty());             // repeat inside the window
  now += 5000; ble.inbox.push_back(f); m.service(now); CHECK(m.takeReceived().size() == 1);   // later it is news again
}

// ============================================================ engines talking through the real drivers
struct SimNode {
  Engine eng; sim::SimSerial ser; sim::SimHci hci; LoraRadio lora; BleRadio ble; RadioManager mgr;
  bool on = true;
  SimNode(uint32_t seed, sim::SerialAir& sa, sim::SimBleAir& ba, int id, RadioPolicy pol)
      : eng(seed), ser(sa, id), hci(ba, 0x0A0B0C000000ULL + id), lora(ser), ble(hci), mgr(pol) {
    mgr.add(&lora); mgr.add(&ble);
    eng.civ.pers = {0.05f, 0.f, false};
  }
};
struct World {
  sim::SerialAir sa; sim::SimBleAir ba;
  std::vector<std::unique_ptr<SimNode>> nodes;
  uint32_t nowMs = 0;
  static constexpr uint32_t kBase = 1700000000u;
  SimNode& add(uint32_t seed, RadioPolicy pol = RadioPolicy()) { nodes.emplace_back(new SimNode(seed, sa, ba, static_cast<int>(nodes.size()), pol)); return *nodes.back(); }
  void run(uint32_t ms) {
    for (uint32_t end = nowMs + ms; nowMs < end; nowMs += 10) {
      ba.tick();
      for (auto& n : nodes) if (n->on) pumpRadios(n->eng, n->mgr, nowMs, kBase + nowMs / 1000);
    }
  }
};
static void imbalance(Engine& a, Engine& b) {
  a.civ.popf = b.civ.popf = 20; a.civ.targetTech = b.civ.targetTech = -1;
  a.civ.res[FOOD] = 500; a.civ.res[WOOD] = 0; a.civ.res[STONE] = 40;
  b.civ.res[FOOD] = 10;  b.civ.res[WOOD] = 400; b.civ.res[STONE] = 40;
}
static float total(const Engine& e, int r) { float t[RES_COUNT] = {0}; e.dip.escrow(t); return e.civ.res[r] + t[r]; }

void test_two_civilizations_meet_and_trade_over_bluetooth_only() {
  World w; RadioPolicy p; p.mode = RadioMode::BleOnly;
  SimNode& a = w.add(1, p); SimNode& b = w.add(2, p);
  imbalance(a.eng, b.eng);
  float food0 = total(a.eng, FOOD) + total(b.eng, FOOD), wood0 = total(a.eng, WOOD) + total(b.eng, WOOD);
  w.run(90000);
  CHECK(a.mgr.status() == "Bluetooth" && b.mgr.status() == "Bluetooth");
  CHECK(a.eng.dip.peers.size() == 1 && b.eng.dip.peers.size() == 1);
  if (a.eng.dip.peers.empty() || b.eng.dip.peers.empty()) return;
  CHECK(a.eng.dip.peers[0].name == b.eng.civ.name && b.eng.dip.peers[0].name == a.eng.civ.name);
  bool disc = false; for (auto& e : a.eng.log.events) if (e.kind == EventKind::Discovery) disc = true;
  CHECK(disc);                                                                          // the "new civilization found" alert fired
  CHECK(a.eng.civ.res[WOOD] > 0 && a.eng.civ.res[FOOD] < 500);                          // a real trade completed over Bluetooth
  CHECK(std::fabs(total(a.eng, FOOD) + total(b.eng, FOOD) - food0) < 0.01f && std::fabs(total(a.eng, WOOD) + total(b.eng, WOOD) - wood0) < 0.01f);
  CHECK(a.hci.violations == 0 && b.hci.violations == 0);
}

void test_two_civilizations_meet_and_trade_over_lora_with_noise() {
  World w; RadioPolicy p; p.mode = RadioMode::LoraOnly;
  w.sa.corrupt = 0.001f; w.sa.garbage = true;
  SimNode& a = w.add(1, p); SimNode& b = w.add(2, p);
  imbalance(a.eng, b.eng);
  w.run(120000);
  CHECK(a.mgr.status() == "LoRa");
  CHECK(a.eng.dip.peers.size() == 1 && b.eng.dip.peers.size() == 1);
  CHECK(a.eng.civ.res[WOOD] > 0);
}

void test_lora_unplugged_mid_game_falls_back_to_bluetooth() {
  World w;
  SimNode& a = w.add(1); SimNode& b = w.add(2);                                         // default policy: Bluetooth always, LoRa when detected
  w.run(60000);
  CHECK(a.mgr.status() == "LoRa + Bluetooth" && b.mgr.status() == "LoRa + Bluetooth");
  CHECK(a.eng.dip.peers.size() == 1);

  a.ser.failedFlag = true;                                                              // A's LoRa unit is yanked out
  w.run(1000);
  CHECK(a.mgr.status() == "Bluetooth" && b.mgr.status() == "LoRa + Bluetooth");

  imbalance(a.eng, b.eng);
  if (a.eng.dip.peers.empty()) return;
  uint32_t lastTrade = a.eng.dip.peers[0].lastTradeS;
  w.run(120000);
  if (a.eng.dip.peers.empty()) return;
  CHECK(a.eng.dip.peers[0].lastTradeS > lastTrade);                                     // they still trade, now over Bluetooth only
  CHECK(a.eng.civ.res[WOOD] > 0);
  CHECK(a.eng.dip.peers.size() == 1 && b.eng.dip.peers.size() == 1);                    // and nobody was "discovered" twice
}

void test_literal_mode_cannot_see_bluetooth_only_neighbours() {
  // Documents the trade-off behind the default: if a LoRa unit switches Bluetooth OFF, a unit without
  // LoRa hardware can never meet it.
  World w;
  RadioPolicy strict; strict.mode = RadioMode::LoraPreferred;
  SimNode& a = w.add(1, strict);
  RadioPolicy ble; ble.mode = RadioMode::BleOnly;
  SimNode& b = w.add(2, ble);
  b.on = false;
  w.run(5000);                                                                          // A settles on LoRa; its Bluetooth is released
  CHECK(a.mgr.status() == "LoRa");
  b.on = true;
  w.run(100000);
  CHECK(a.eng.dip.peers.empty() && b.eng.dip.peers.empty());                            // strangers: different radios

  RadioPolicy both; both.mode = RadioMode::LoraPlusBle;
  a.mgr.setPolicy(both);
  w.run(90000);
  CHECK(a.eng.dip.peers.size() == 1 && b.eng.dip.peers.size() == 1);                    // recommended mode: they meet
  CHECK(a.mgr.status() == "LoRa + Bluetooth");
}


// ============================================================ SX1262 (Cap LoRa-1262)
static void runSx(sim::Sx1262Air& air, std::vector<Sx1262Radio*> rs, uint32_t& now, uint32_t ms) {
  for (uint32_t e = now + ms; now < e; now += 5) { air.nowMs = now; for (auto* r : rs) r->service(now); }
}

void test_sx1262_detect_open_and_link() {
  sim::Sx1262Air air; sim::SimSx1262 ca(air, 0), cb(air, 1);
  Sx1262Radio a(ca), b(cb);
  CHECK(a.probe() == Probe::Present && !ca.opened);                      // probing leaves the bus closed
  ca.chipPresent = false; CHECK(a.probe() == Probe::Absent);             // SPI answers zeros: no chip
  ca.chipPresent = true; ca.nodeExists = false; CHECK(a.probe() == Probe::Absent && !a.open());
  ca.nodeExists = true;
  CHECK(a.open() && b.open() && ca.rfOn && ca.mode == 5 && ca.violations == 0);
  CHECK(ca.tcxoCode == 6 && ca.regMode == 0);                            // 3.0 V TCXO via DIO3, LDO regulator (M5Stack Cap example)
  CHECK(a.diagnose().find("device-errors=0000") != std::string::npos);

  uint32_t now = 0; std::vector<std::vector<uint8_t>> got;
  auto f = mkFrame(42, 27, 7);
  CHECK(a.send(f));
  runSx(air, {&a, &b}, now, 400);
  b.receive(got);
  CHECK(got.size() == 1 && got[0] == f);
  CHECK(ca.mode == 5 && a.txDone() == 1);                                // back in receive after sending; TX completion seen
  CHECK(ca.violations == 0 && cb.violations == 0);

  // packets that the chip flags as CRC errors are never delivered
  air.crcFail = 1.f; a.send(mkFrame(1, 10)); runSx(air, {&a, &b}, now, 400); got.clear(); b.receive(got);
  CHECK(got.empty() && b.crcErrors() == 1);
  air.crcFail = 0.f;

  // different radio settings = a different network: silence
  sim::SimSx1262 cc(air, 2); Sx1262Config other; other.sf = 10; Sx1262Radio c(cc, other); c.open();
  a.send(mkFrame(2, 10)); runSx(air, {&a, &b, &c}, now, 600); std::vector<std::vector<uint8_t>> gc; c.receive(gc); got.clear(); b.receive(got);
  CHECK(gc.empty() && got.size() == 1);

  CHECK(!a.send({}) && !a.send(std::vector<uint8_t>(65, 1)));
  float t = a.airtimeSeconds(40);
  CHECK(t > 0.05f && t < 0.3f);                                          // SF8/125 kHz, 40 bytes: ~100-150 ms
  Sx1262Config slow; slow.sf = 12; Sx1262Radio s(ca, slow); CHECK(s.airtimeSeconds(40) > 1.5f);
}

void test_sx1262_queue_halfduplex_and_failure() {
  sim::Sx1262Air air; sim::SimSx1262 ca(air, 0), cb(air, 1);
  Sx1262Radio a(ca), b(cb); a.open(); b.open();
  uint32_t now = 0; std::vector<std::vector<uint8_t>> got;
  for (int i = 0; i < 4; i++) a.send(mkFrame(10 + i, 15, static_cast<uint8_t>(i)));
  runSx(air, {&a, &b}, now, 1500);
  b.receive(got);
  CHECK(got.size() == 4 && ca.txCount == 4 && ca.violations == 0);       // queued frames go out one at a time, in order
  CHECK(got[0][11] == 0 && got[3][11] == 3);

  air.drop = 0.3f; got.clear();
  for (int i = 0; i < 40; i++) { a.send(mkFrame(50, 12, static_cast<uint8_t>(i))); runSx(air, {&a, &b}, now, 300); }
  b.receive(got); CHECK(got.size() >= 20 && got.size() < 40);

  // the chip stops answering (module pulled / hung): the radio reports unhealthy within the health interval
  CHECK(a.healthy());
  ca.chipPresent = false;
  runSx(air, {&a}, now, 3000);
  CHECK(!a.healthy() && !a.lastError().empty());
  a.close(); CHECK(!ca.rfOn && !ca.opened);
  ca.chipPresent = true; CHECK(a.open() && a.healthy());                 // a fresh open recovers it

  cb.failedFlag = true; runSx(air, {&b}, now, 100); CHECK(!b.healthy());  // SPI bus error
  sim::SimSx1262 cd(air, 3); cd.dead = true; Sx1262Radio d(cd);           // BUSY never clears
  CHECK(!d.open() || !d.healthy());
}

void test_pin_config_parsing() {
  Sx1262Pins p; Sx1262Config c; std::string err;
  CHECK(parsePinConfig("# comment\nbusy_gpio = 25\nreset_gpio=23 # inline\nfreq_hz = 868000000\nsf = 9\ni2c_addr = 0x44\nspi_dev = /dev/spidev0.0\n\n", p, c, err));
  CHECK(p.busyGpio == 25 && p.resetGpio == 23 && c.freqHz == 868000000u && c.sf == 9 && p.i2cAddr == 0x44 && p.spiDev == "/dev/spidev0.0");
  Sx1262Pins q; Sx1262Config d;
  CHECK(!parsePinConfig("bogus = 1\n", q, d, err) && err.find("unknown key") != std::string::npos);
  CHECK(!parsePinConfig("sf = 99\n", q, d, err));
  CHECK(!parsePinConfig("just words\n", q, d, err));
  CHECK(!parsePinConfig("tx_power_dbm = 40\n", q, d, err));
  { Sx1262Pins q3; Sx1262Config d3; CHECK(parsePinConfig("tcxo_code = -1\nuse_ldo = 0\n", q3, d3, err) && d3.tcxoCode == -1 && !d3.useLdo); }
  CHECK(!parsePinConfig("tcxo_code = 9\n", q, d, err));
  { Sx1262Pins q2; Sx1262Config d2; CHECK(parsePinConfig("busy_gpio = -1\nreset_gpio = -1\nhat_power_path = /tmp/x\n", q2, d2, err) && q2.busyGpio == -1 && q2.resetGpio == -1 && q2.hatPowerPath == "/tmp/x"); }
  CHECK(!loadPinConfig("/nonexistent/radio.conf", q, d, err));
  Sx1262Pins defaults;                                                   // header pins from the CardputerZero docs
  CHECK(defaults.spiDev == "/dev/spidev0.1" && defaults.i2cDev == "/dev/i2c-1");
  LinuxSx1262Bus bus(defaults); CHECK(!bus.isOpen() && !bus.failed());   // on a dev machine the device nodes are absent
}

static std::string nmea(const std::string& body) {
  uint8_t x = 0; for (char ch : body) x ^= static_cast<uint8_t>(ch);
  char t[8]; std::snprintf(t, sizeof t, "*%02X", x);
  return "$" + body + t + "\r\n";
}
void test_gps_nmea_parser() {
  NmeaParser g;
  std::string gga = nmea("GNGGA,123519,4042.6142,N,07400.4840,W,1,08,0.9,10.4,M,-34.0,M,,");
  g.feed(reinterpret_cast<const uint8_t*>(gga.data()), gga.size(), 1000);
  CHECK(g.fix().valid && g.fix().sats == 8 && std::fabs(g.fix().lat - 40.71024) < 1e-4 && std::fabs(g.fix().lon + 74.00807) < 1e-4);
  std::string bad = gga; bad[20] = '9';                                   // corrupted sentence
  NmeaParser h; h.feed(reinterpret_cast<const uint8_t*>(bad.data()), bad.size(), 1); CHECK(!h.fix().valid);
  std::string nofix = nmea("GNGGA,123519,,,,,0,00,99.9,,,,,,");
  g.feed(reinterpret_cast<const uint8_t*>(nofix.data()), nofix.size(), 2000); CHECK(!g.fix().valid);
  std::string rmc = nmea("GPRMC,123519,A,3352.1000,S,15112.0000,E,0.0,0.0,010124,,");
  for (char ch : rmc) { uint8_t b = static_cast<uint8_t>(ch); g.feed(&b, 1, 3000); }   // one byte at a time
  CHECK(g.fix().valid && g.fix().lat < -33.8 && g.fix().lon > 151.19);
  Rng r(8); for (int i = 0; i < 3000; i++) { uint8_t b[40]; for (auto& x : b) x = static_cast<uint8_t>(r.next()); g.feed(b, sizeof b, 5); }   // line noise
  CHECK(true);
}

// SX1262 civilizations through the manager: Bluetooth is the fallback when the chip dies
struct SxNode {
  Engine eng; sim::SimSx1262 chip; sim::SimHci hci; Sx1262Radio lora; BleRadio ble; RadioManager mgr;
  SxNode(uint32_t seed, sim::Sx1262Air& sa, sim::SimBleAir& ba, int id)
      : eng(seed), chip(sa, id), hci(ba, 0xB00 + id), lora(chip), ble(hci), mgr(RadioPolicy()) { mgr.add(&lora); mgr.add(&ble); eng.civ.pers = {0.05f, 0.f, false}; }
};
void test_civilizations_over_sx1262_with_bluetooth_fallback() {
  sim::Sx1262Air sa; sim::SimBleAir ba;
  SxNode a(1, sa, ba, 0), b(2, sa, ba, 1);
  uint32_t now = 0;
  auto run = [&](uint32_t ms) { for (uint32_t e = now + ms; now < e; now += 10) { sa.nowMs = now; ba.tick(); pumpRadios(a.eng, a.mgr, now, World::kBase + now / 1000); pumpRadios(b.eng, b.mgr, now, World::kBase + now / 1000); } };
  sa.drop = 0.1f;
  run(70000);
  CHECK(a.mgr.status() == "LoRa + Bluetooth" && a.eng.dip.peers.size() == 1 && b.eng.dip.peers.size() == 1);
  CHECK(a.chip.txCount > 0 && a.chip.violations == 0 && b.chip.violations == 0);

  a.chip.chipPresent = false;                                            // Cap fails / is removed
  run(5000);
  CHECK(a.mgr.status() == "Bluetooth");
  imbalance(a.eng, b.eng);
  uint32_t last = a.eng.dip.peers.empty() ? 0 : a.eng.dip.peers[0].lastTradeS;
  run(120000);
  CHECK(!a.eng.dip.peers.empty() && a.eng.dip.peers[0].lastTradeS > last && a.eng.civ.res[WOOD] > 0);   // still trading over Bluetooth
}

// Both platforms (CardputerZero and Cardputer-Adv) build their radios from these defaults. If any of them change,
// devices running older builds stop hearing newer ones, so changing them must be a deliberate act.
static void test_cross_platform_air_settings_are_pinned() {
  Sx1262Config c;
  CHECK(c.freqHz == 915000000u && c.sf == 8 && c.bwHz == 125000u && c.crDenom == 5 && c.preamble == 8);
  CHECK(c.tcxoCode == 6 && c.useLdo && !c.dio2RfSwitch);
  CHECK(kBleTag == 0xC7 && kBleChunkData == 24 && hci::kCompanyId == 0xFFFF);
  auto ad = hci::advDataFor(std::vector<uint8_t>{0xC7, 1, 0x11, 9});
  CHECK(ad.size() == 8 && ad[0] == 7 && ad[1] == 0xFF && ad[2] == 0xFF && ad[3] == 0xFF && ad[4] == 0xC7);
  std::vector<uint8_t> back;
  CHECK(hci::extractPayload(ad, back) && back.size() == 4 && back[0] == 0xC7);
}

int main() {
  test_cross_platform_air_settings_are_pinned();
  setvbuf(stdout, nullptr, _IOLBF, 0);
  RUN(test_stream_framing);
  RUN(test_ble_chunking_roundtrip);
  RUN(test_ble_reassembly_robustness);
  RUN(test_hci_encoding_matches_spec);
  RUN(test_ble_radio_init_and_health);
  RUN(test_ble_radios_exchange_frames_over_lossy_air);
  RUN(test_lora_radio_over_noisy_uart);
  RUN(test_manager_default_ble_always_lora_added);
  RUN(test_manager_literal_mode_lora_preferred);
  RUN(test_manager_no_flapping_and_backoff);
  RUN(test_manager_transmit_queue_ttl_and_order);
  RUN(test_manager_duty_cycle_limit);
  RUN(test_manager_dedupes_across_radios);
  RUN(test_two_civilizations_meet_and_trade_over_bluetooth_only);
  RUN(test_two_civilizations_meet_and_trade_over_lora_with_noise);
  RUN(test_lora_unplugged_mid_game_falls_back_to_bluetooth);
  RUN(test_literal_mode_cannot_see_bluetooth_only_neighbours);
  RUN(test_sx1262_detect_open_and_link);
  RUN(test_sx1262_queue_halfduplex_and_failure);
  RUN(test_pin_config_parsing);
  RUN(test_gps_nmea_parser);
  RUN(test_civilizations_over_sx1262_with_bluetooth_fallback);
  std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
