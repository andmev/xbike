#pragma once
// Byte reader for the libFuzzer targets: every read succeeds (zeros once the input is used up), so a
// target decodes any byte string into a valid operation stream. done() ends the stream.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace fuzz {

class Input {
 public:
  Input(const std::uint8_t* data, std::size_t size) : p_(data), n_(size) {}
  bool done() const { return i_ >= n_; }
  std::uint8_t u8() { return i_ < n_ ? p_[i_++] : 0; }
  std::uint16_t u16() {
    const std::uint16_t lo = u8();
    return static_cast<std::uint16_t>(lo | static_cast<std::uint16_t>(u8() << 8U));
  }
  std::uint32_t u32() {
    const std::uint32_t lo = u16();
    return lo | (static_cast<std::uint32_t>(u16()) << 16U);
  }
  bool flag() { return (u8() & 1U) != 0; }
  // A time step: mostly small (bounce, debounce, repeat scales), sometimes seconds, rarely huge.
  std::uint64_t dt() {
    switch (u8() & 7U) {
      case 0: return u8();                                                // < 8 ms
      case 1: case 2: return u16();                                       // < 2 s
      case 3: case 4: return static_cast<std::uint64_t>(u16()) * 16U;     // < 32 s
      case 5: return static_cast<std::uint64_t>(u16()) * 1024U;           // < 34 min
      case 6: return static_cast<std::uint64_t>(u32()) * 64U;             // up to ~97 days
      default: return 0;                                                  // the same tick
    }
  }

 private:
  const std::uint8_t* p_;
  std::size_t n_;
  std::size_t i_ = 0;
};

// An invariant failed: print and abort, so libFuzzer records a crash artefact.
[[noreturn]] inline void fail(const char* what, const char* file, int line, unsigned long long a,
                              unsigned long long b) {
  std::fprintf(stderr, "INVARIANT VIOLATED at %s:%d: %s (%llu, %llu)\n", file, line, what, a, b);
  std::abort();
}

}  // namespace fuzz

#define FUZZ_CHECK2(cond, a, b)                                                                  \
  do {                                                                                           \
    if (!(cond))                                                                                 \
      ::fuzz::fail(#cond, __FILE__, __LINE__, static_cast<unsigned long long>(a),                \
                   static_cast<unsigned long long>(b));                                          \
  } while (0)
#define FUZZ_CHECK(cond) FUZZ_CHECK2(cond, 0, 0)
