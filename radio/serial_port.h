#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace cz {

class ISerialPort {
 public:
  virtual ~ISerialPort() {}
  virtual bool exists() = 0;                    // does the device node exist?
  virtual bool open() = 0;
  virtual void close() = 0;
  virtual bool isOpen() const = 0;
  virtual bool failed() const = 0;              // an I/O error occurred (e.g. adapter unplugged)
  virtual int write(const uint8_t* d, size_t n) = 0;   // bytes written, <0 on error
  virtual int read(uint8_t* d, size_t cap) = 0;        // NON-blocking: 0 = nothing, <0 = error
};

// termios-based port: raw 8N1, no flow control.
class PosixSerialPort : public ISerialPort {
 public:
  PosixSerialPort(std::string path, int baud) : path_(std::move(path)), baud_(baud) {}
  ~PosixSerialPort() override { close(); }
  bool exists() override;
  bool open() override;
  void close() override;
  bool isOpen() const override { return fd_ >= 0; }
  bool failed() const override { return failed_; }
  int write(const uint8_t* d, size_t n) override;
  int read(uint8_t* d, size_t cap) override;

 private:
  std::string path_;
  int baud_, fd_ = -1;
  bool failed_ = false;
};

}  // namespace cz
