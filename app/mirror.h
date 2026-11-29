// Screen mirror for remote play: a tiny TCP server on 127.0.0.1 (reach it through an SSH tunnel).
// Protocol: server -> client: "CZFR" + 320*170*3 bytes RGB888, sent whenever the picture changes.
//           client -> server: one byte per key: z c f x (left right up down), 1-4, m, q, Enter, Esc, Tab.
// Only the loopback interface is bound, so nothing on the network can reach it without SSH.
#pragma once
#include <string>
#include <vector>
#include "gfx.h"
#include "ui.h"

namespace cz {

class Mirror {
 public:
  ~Mirror() { stop(); }
  bool start(int port);                       // port 0 = pick a free one (tests)
  void stop();
  bool running() const { return lfd_ >= 0; }
  bool hasClient() const { return cfd_ >= 0; }
  int port() const { return port_; }
  const std::string& error() const { return err_; }

  void pump();                                // accept, flush pending frame, read keys (non-blocking)
  void publish(const Canvas& c);              // queue a frame if a viewer is attached and the picture changed
  std::vector<Key> takeKeys();                 // navigation keys only (events are consumed)
  std::vector<KeyEvent> takeEvents();          // keys plus typed characters
  static Key keyFromByte(uint8_t b);

 private:
  void dropClient();
  int lfd_ = -1, cfd_ = -1, port_ = 0;
  std::vector<uint8_t> out_;
  size_t off_ = 0;
  uint64_t lastHash_ = 0;
  bool haveHash_ = false;
  std::vector<KeyEvent> keys_;
  std::string err_;
};

}  // namespace cz
