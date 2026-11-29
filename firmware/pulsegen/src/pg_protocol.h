#pragma once
// Line protocol of the pulse generator (see ../README.md). Plain C++ with no Zephyr includes.
#include <cstddef>
#include <cstdint>

#include "pg_schedule.h"

namespace pg {

// What the protocol needs from the hardware side. Implemented by main.cpp on the board, by a fake in tests.
class Host {
 public:
  virtual ~Host() = default;
  virtual bool running() = 0;           // pulses are being emitted right now
  virtual bool start() = 0;             // begin emitting the schedule from tick 0 = now; false if impossible
  virtual void stop() = 0;              // stop and release the line
  virtual std::uint32_t emitted() = 0;  // pulses started since the last start()
};

constexpr std::size_t kMaxLine = 63;
constexpr std::size_t kReplyMax = 128;

class Protocol {
 public:
  Protocol(Schedule& s, Host& h) : s_(s), h_(h) {}
  // Feed one received byte. When it completes a line that needs an answer, the answer (ends with '\n',
  // NUL-terminated) is written to `out` and its length returned; otherwise 0.
  std::size_t feed(std::uint8_t c, char* out, std::size_t cap);
  bool loading() const { return load_expected_ != 0; }

 private:
  std::size_t handle_load_line(char* out, std::size_t cap);
  std::size_t handle_command(char* out, std::size_t cap);

  Schedule& s_;
  Host& h_;
  char line_[kMaxLine + 1] = {};
  std::size_t len_ = 0;
  bool overflow_ = false;
  std::uint32_t load_expected_ = 0;  // 0 = not loading
  std::uint32_t load_got_ = 0;
};

}  // namespace pg
