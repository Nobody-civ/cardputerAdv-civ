#include "mirror.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>

namespace cz {

Key Mirror::keyFromByte(uint8_t b) {
  switch (b) {
    case 'z': return Key::Left;
    case 'c': return Key::Right;
    case 'f': return Key::Up;
    case 'x': return Key::Down;
    case '1': return Key::N1;
    case '2': return Key::N2;
    case '3': return Key::N3;
    case '4': return Key::N4;
    case 'm': return Key::M;
    case 'q': return Key::Q;
    case 'r': return Key::R;
    case 'n': return Key::N;
    case 'k': return Key::K;
    case 127: case 8: return Key::Backspace;
    case '\n': case '\r': return Key::Enter;
    case 27: return Key::Esc;
    case '\t': return Key::Tab;
    default: return Key::None;
  }
}

bool Mirror::start(int port) {
  stop();
  int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) { err_ = std::string("socket: ") + std::strerror(errno); return false; }
  int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a;
  std::memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);        // loopback only, on purpose
  a.sin_port = htons(static_cast<uint16_t>(port));
  if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(fd, 1) != 0) {
    err_ = std::string("mirror port ") + std::to_string(port) + ": " + std::strerror(errno);
    ::close(fd);
    return false;
  }
  socklen_t len = sizeof a;
  ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
  port_ = ntohs(a.sin_port);
  lfd_ = fd;
  return true;
}

void Mirror::dropClient() {
  if (cfd_ >= 0) ::close(cfd_);
  cfd_ = -1;
  out_.clear(); off_ = 0;
  haveHash_ = false;
}

void Mirror::stop() {
  dropClient();
  if (lfd_ >= 0) ::close(lfd_);
  lfd_ = -1;
}

void Mirror::pump() {
  if (lfd_ < 0) return;
  int nfd = ::accept4(lfd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (nfd >= 0) {                                    // a new viewer replaces the old one
    dropClient();
    cfd_ = nfd;
    int one = 1;
    ::setsockopt(cfd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  }
  if (cfd_ < 0) return;
  if (off_ < out_.size()) {
    ssize_t n = ::send(cfd_, out_.data() + off_, out_.size() - off_, MSG_NOSIGNAL);
    if (n > 0) off_ += static_cast<size_t>(n);
    else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) { dropClient(); return; }
    if (off_ >= out_.size()) { out_.clear(); off_ = 0; }
  }
  uint8_t buf[64];
  for (;;) {
    ssize_t n = ::recv(cfd_, buf, sizeof buf, 0);
    if (n > 0) {
      for (ssize_t i = 0; i < n; i++) {
        uint8_t b = buf[i];
        bool printable = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == ' ' || b == '-' || b == '\'';
        KeyEvent e{keyFromByte(b), printable ? static_cast<char>(b) : static_cast<char>(0)};
        if ((e.key != Key::None || e.ch) && keys_.size() < 256) keys_.push_back(e);
      }
    } else if (n == 0) { dropClient(); return; }                                   // viewer closed
    else { if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) dropClient(); break; }
  }
}

void Mirror::publish(const Canvas& c) {
  if (cfd_ < 0 || off_ < out_.size()) return;        // nobody watching, or the last frame is still in flight
  uint64_t h = 1469598103934665603ull;
  const uint16_t* p = c.data();
  for (int i = 0; i < kW * kH; i++) h = (h ^ p[i]) * 1099511628211ull;
  if (haveHash_ && h == lastHash_) return;
  lastHash_ = h; haveHash_ = true;
  out_.clear();
  out_.reserve(4 + kW * kH * 3);
  for (char ch : {'C', 'Z', 'F', 'R'}) out_.push_back(static_cast<uint8_t>(ch));
  for (int i = 0; i < kW * kH; i++) { int r, g, b; unpack(p[i], r, g, b); out_.push_back(static_cast<uint8_t>(r)); out_.push_back(static_cast<uint8_t>(g)); out_.push_back(static_cast<uint8_t>(b)); }
  off_ = 0;
  pump();                                            // start sending right away
}

std::vector<Key> Mirror::takeKeys() {
  std::vector<Key> k;
  for (auto& e : takeEvents()) if (e.key != Key::None) k.push_back(e.key);
  return k;
}

std::vector<KeyEvent> Mirror::takeEvents() {
  std::vector<KeyEvent> k;
  k.swap(keys_);
  return k;
}

}  // namespace cz
