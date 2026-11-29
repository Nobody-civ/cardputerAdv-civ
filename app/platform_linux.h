// Linux device glue for the CardputerZero: LCD framebuffer, keyboard (evdev) and speaker (aplay).
#pragma once
#include <string>
#include <vector>
#include "gfx.h"
#include "tones.h"
#include "ui.h"

namespace cz {

class Framebuffer {
 public:
  ~Framebuffer() { close(); }
  bool open(const std::string& path = "/dev/fb0");
  void close();
  bool isOpen() const { return mem_ != nullptr; }
  void present(const Canvas& c);               // copies only when the picture changed
  const std::string& error() const { return err_; }
 private:
  int fd_ = -1;
  uint8_t* mem_ = nullptr;
  size_t len_ = 0, stride_ = 0;
  uint64_t lastHash_ = 0;
  std::string err_;
};

class Keyboard {
 public:
  ~Keyboard() { close(); }
  bool open();                                  // finds the "tca8418c" input device, grabs it exclusively
  void close();
  bool isOpen() const { return fd_ >= 0; }
  std::vector<KeyEvent> poll();                 // non-blocking
  const std::string& error() const { return err_; }
  static Key mapKey(int linuxCode);             // exposed for tests
  static char mapChar(int linuxCode);           // typed character for the naming screen (0 = none)
 private:
  int fd_ = -1;
  std::string err_;
};

class Speaker {
 public:
  Speaker(std::string device);
  ~Speaker();
  void play(EventKind kind, int volume);        // fire and forget; skips if a sound is still playing (except danger)
  void reap();                                  // call regularly; notices aplay failures and falls back to "default"
 private:
  std::string path(EventKind kind, int volume);
  std::vector<std::string> devices_;
  size_t devIdx_ = 0;
  int pid_ = 0;
};

uint32_t monotonicMs();
uint32_t wallSeconds();
std::string homeDir();
bool makeDirs(const std::string& path);

}  // namespace cz
