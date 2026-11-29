#include "platform_linux.h"
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

namespace cz {

uint32_t monotonicMs() {
  timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(ts.tv_sec * 1000ull + ts.tv_nsec / 1000000ull);
}
uint32_t wallSeconds() { return static_cast<uint32_t>(time(nullptr)); }
std::string homeDir() { const char* h = std::getenv("HOME"); return h && *h ? h : "/tmp"; }
bool makeDirs(const std::string& path) {
  std::string cur;
  for (size_t i = 0; i <= path.size(); i++) {
    if (i == path.size() || path[i] == '/') { if (!cur.empty()) { if (::mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false; } }
    if (i < path.size()) cur += path[i];
  }
  return true;
}

// ---------------------------------------------------------------- framebuffer
bool Framebuffer::open(const std::string& path) {
  fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
  if (fd_ < 0) { err_ = path + ": " + std::strerror(errno); return false; }
  fb_var_screeninfo v; fb_fix_screeninfo f;
  if (::ioctl(fd_, FBIOGET_VSCREENINFO, &v) < 0 || ::ioctl(fd_, FBIOGET_FSCREENINFO, &f) < 0) { err_ = "cannot query framebuffer"; close(); return false; }
  if (v.bits_per_pixel != 16 || v.xres != static_cast<unsigned>(kW) || v.yres != static_cast<unsigned>(kH)) {
    err_ = "unsupported display " + std::to_string(v.xres) + "x" + std::to_string(v.yres) + "@" + std::to_string(v.bits_per_pixel) + " (need 320x170 RGB565)";
    close(); return false;
  }
  stride_ = f.line_length;
  len_ = stride_ * v.yres;
  void* m = ::mmap(nullptr, len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
  if (m == MAP_FAILED) { err_ = std::string("mmap: ") + std::strerror(errno); close(); return false; }
  mem_ = static_cast<uint8_t*>(m);
  return true;
}
void Framebuffer::close() {
  if (mem_) ::munmap(mem_, len_);
  mem_ = nullptr;
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}
void Framebuffer::present(const Canvas& c) {
  if (!mem_) return;
  uint64_t h = 1469598103934665603ull;
  const uint16_t* p = c.data();
  for (int i = 0; i < kW * kH; i++) h = (h ^ p[i]) * 1099511628211ull;
  if (h == lastHash_) return;
  lastHash_ = h;
  for (int y = 0; y < kH; y++) std::memcpy(mem_ + y * stride_, p + y * kW, kW * 2);
}

// ---------------------------------------------------------------- keyboard
Key Keyboard::mapKey(int code) {
  switch (code) {
    case KEY_Z: case KEY_LEFT: return Key::Left;                       // navigation: F up, X down, Z left, C right
    case KEY_C: case KEY_RIGHT: return Key::Right;
    case KEY_F: case KEY_UP: return Key::Up;
    case KEY_X: case KEY_DOWN: return Key::Down;
    case KEY_ENTER: case KEY_KPENTER: case KEY_SPACE: return Key::Enter;
    case KEY_ESC: return Key::Esc;
    case KEY_BACKSPACE: return Key::Backspace;
    case KEY_TAB: return Key::Tab;
    case KEY_1: return Key::N1;
    case KEY_2: return Key::N2;
    case KEY_3: return Key::N3;
    case KEY_4: return Key::N4;
    case KEY_M: return Key::M;
    case KEY_Q: return Key::Q;
    case KEY_R: return Key::R;
    case KEY_N: return Key::N;
    case KEY_K: return Key::K;
    default: return Key::None;
  }
}

char Keyboard::mapChar(int code) {
  static const char row1[] = "qwertyuiop", row2[] = "asdfghjkl", row3[] = "zxcvbnm";
  if (code >= 16 && code <= 25) return row1[code - 16];
  if (code >= 30 && code <= 38) return row2[code - 30];
  if (code >= 44 && code <= 50) return row3[code - 44];
  if (code >= 2 && code <= 10) return static_cast<char>('1' + (code - 2));
  switch (code) {
    case KEY_0: return '0';
    case KEY_SPACE: return ' ';
    case KEY_MINUS: return '-';
    case KEY_APOSTROPHE: return '\'';
    default: return 0;
  }
}

bool Keyboard::open() {
  DIR* d = ::opendir("/sys/class/input");
  if (!d) { err_ = "no /sys/class/input"; return false; }
  std::string found;
  while (dirent* e = ::readdir(d)) {
    std::string n = e->d_name;
    if (n.compare(0, 5, "event") != 0) continue;
    std::ifstream f("/sys/class/input/" + n + "/device/name");
    std::string name; std::getline(f, name);
    if (name.find("tca8418") != std::string::npos) { found = "/dev/input/" + n; break; }
  }
  ::closedir(d);
  if (found.empty()) { err_ = "keyboard (tca8418c) not found"; return false; }
  fd_ = ::open(found.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) { err_ = found + ": " + std::strerror(errno) + " (user must be in the input group)"; return false; }
  ::ioctl(fd_, EVIOCGRAB, 1);                    // keep the launcher from also reacting to our keys
  return true;
}
void Keyboard::close() {
  if (fd_ >= 0) { ::ioctl(fd_, EVIOCGRAB, 0); ::close(fd_); }
  fd_ = -1;
}
std::vector<KeyEvent> Keyboard::poll() {
  std::vector<KeyEvent> out;
  if (fd_ < 0) return out;
  input_event ev[32];
  for (;;) {
    ssize_t n = ::read(fd_, ev, sizeof ev);
    if (n <= 0) break;
    for (size_t i = 0; i < static_cast<size_t>(n) / sizeof(input_event); i++)
      if (ev[i].type == EV_KEY && (ev[i].value == 1 || ev[i].value == 2)) { KeyEvent e{mapKey(ev[i].code), mapChar(ev[i].code)}; if (e.key != Key::None || e.ch) out.push_back(e); }
  }
  return out;
}

// ---------------------------------------------------------------- speaker
Speaker::Speaker(std::string device) {
  devices_.push_back(std::move(device));
  devices_.push_back("default");
  signal(SIGCHLD, SIG_DFL);
}
Speaker::~Speaker() { if (pid_ > 0) { ::kill(pid_, SIGTERM); ::waitpid(pid_, nullptr, 0); } }

std::string Speaker::path(EventKind kind, int volume) {
  std::string p = "/tmp/civ-zero-tone-" + std::to_string(static_cast<int>(kind)) + "-" + std::to_string(volume) + ".wav";
  struct stat st;
  if (::stat(p.c_str(), &st) != 0) {
    auto w = wavFile(makeTone(kind, volume));
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return "";
    std::fwrite(w.data(), 1, w.size(), f);
    std::fclose(f);
  }
  return p;
}
void Speaker::reap() {
  if (pid_ <= 0) return;
  int st = 0;
  pid_t r = ::waitpid(pid_, &st, WNOHANG);
  if (r == pid_) {
    pid_ = 0;
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0) && devIdx_ + 1 < devices_.size()) devIdx_++;   // device failed: try the default one next time
  }
}
void Speaker::play(EventKind kind, int volume) {
  reap();
  if (pid_ > 0) { if (kind != EventKind::Danger) return; ::kill(pid_, SIGTERM); ::waitpid(pid_, nullptr, 0); pid_ = 0; }
  std::string file = path(kind, volume);
  if (file.empty()) return;
  pid_t p = ::fork();
  if (p == 0) {
    int dn = ::open("/dev/null", O_RDWR);
    if (dn >= 0) { ::dup2(dn, 0); ::dup2(dn, 1); ::dup2(dn, 2); }
    ::execlp("aplay", "aplay", "-q", "-D", devices_[devIdx_].c_str(), file.c_str(), static_cast<char*>(nullptr));
    ::_exit(127);
  }
  pid_ = p > 0 ? p : 0;
}

}  // namespace cz
