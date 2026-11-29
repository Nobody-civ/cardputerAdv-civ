#include "serial_port.h"
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

namespace cz {

namespace {
speed_t baudConst(int b) {
  switch (b) {
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    case 230400: return B230400;
    default: return B9600;
  }
}
}  // namespace

bool PosixSerialPort::exists() {
  struct stat st;
  return ::stat(path_.c_str(), &st) == 0 && S_ISCHR(st.st_mode);
}

bool PosixSerialPort::open() {
  if (fd_ >= 0) return true;
  int fd = ::open(path_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return false;
  struct termios t;
  if (tcgetattr(fd, &t) != 0) { ::close(fd); return false; }
  cfmakeraw(&t);
  t.c_cflag |= (CLOCAL | CREAD);
  t.c_cflag &= ~(CSTOPB | CRTSCTS | PARENB);
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  cfsetispeed(&t, baudConst(baud_));
  cfsetospeed(&t, baudConst(baud_));
  if (tcsetattr(fd, TCSANOW, &t) != 0) { ::close(fd); return false; }
  tcflush(fd, TCIOFLUSH);
  fd_ = fd;
  failed_ = false;
  return true;
}

void PosixSerialPort::close() {
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}

int PosixSerialPort::write(const uint8_t* d, size_t n) {
  if (fd_ < 0) return -1;
  size_t done = 0;
  while (done < n) {
    ssize_t w = ::write(fd_, d + done, n - done);
    if (w > 0) { done += static_cast<size_t>(w); continue; }
    if (w < 0 && errno == EINTR) continue;
    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;   // kernel buffer full: report a short write
    failed_ = true;
    return -1;
  }
  return static_cast<int>(done);
}

int PosixSerialPort::read(uint8_t* d, size_t cap) {
  if (fd_ < 0) return -1;
  ssize_t r = ::read(fd_, d, cap);
  if (r >= 0) return static_cast<int>(r);   // 0 with VMIN=0 just means "nothing yet"
  if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return 0;
  failed_ = true;
  return -1;
}

}  // namespace cz
