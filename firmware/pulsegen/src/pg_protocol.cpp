#include "pg_protocol.h"

namespace pg {
namespace {

// Tiny bounded writer: no printf, so the host build and the MCU build behave the same.
class Out {
 public:
  Out(char* b, std::size_t cap) : b_(b), cap_(cap) {
    if (cap_) b_[0] = '\0';
  }
  Out& s(const char* str) {
    while (*str) put(*str++);
    return *this;
  }
  Out& u(std::uint32_t v) {
    char tmp[11];
    int n = 0;
    do {
      tmp[n++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v);
    while (n) put(tmp[--n]);
    return *this;
  }
  std::size_t end() {
    put('\n');
    return n_;
  }

 private:
  void put(char c) {
    if (n_ + 1 < cap_) {
      b_[n_++] = c;
      b_[n_] = '\0';
    }
  }
  char* b_;
  std::size_t cap_;
  std::size_t n_ = 0;
};

bool parse_u32(const char* p, std::uint32_t& v) {
  if (*p == '\0') return false;
  std::uint64_t r = 0;
  for (; *p; ++p) {
    if (*p < '0' || *p > '9') return false;
    r = r * 10 + static_cast<std::uint64_t>(*p - '0');
    if (r > 0xFFFFFFFFULL) return false;
  }
  v = static_cast<std::uint32_t>(r);
  return true;
}

bool streq(const char* a, const char* b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

}  // namespace

std::size_t Protocol::feed(std::uint8_t c, char* out, std::size_t cap) {
  if (c == '\r') return 0;
  if (c != '\n') {
    if (len_ < kMaxLine) {
      line_[len_++] = static_cast<char>(c);
    } else {
      overflow_ = true;
    }
    return 0;
  }
  line_[len_] = '\0';
  const bool too_long = overflow_;
  const std::size_t n = len_;
  len_ = 0;
  overflow_ = false;
  if (too_long) {
    if (load_expected_) {
      load_expected_ = 0;
      s_.clear();
    }
    return Out(out, cap).s("ERR line too long").end();
  }
  if (n == 0) return 0;
  return load_expected_ ? handle_load_line(out, cap) : handle_command(out, cap);
}

std::size_t Protocol::handle_load_line(char* out, std::size_t cap) {
  std::uint32_t v = 0;
  const std::uint32_t k = load_got_ + 1;
  if (!parse_u32(line_, v)) {
    load_expected_ = 0;
    s_.clear();
    return Out(out, cap).s("ERR load line ").u(k).s(": not a number, load aborted").end();
  }
  if (!s_.push(v)) {
    load_expected_ = 0;
    s_.clear();
    return Out(out, cap).s("ERR load line ").u(k).s(": not strictly increasing, load aborted").end();
  }
  if (++load_got_ == load_expected_) {
    load_expected_ = 0;
    return Out(out, cap).s("OK LOADED ").u(s_.size()).end();
  }
  return 0;
}

std::size_t Protocol::handle_command(char* out, std::size_t cap) {
  char* arg = line_;
  while (*arg && *arg != ' ') ++arg;
  if (*arg == ' ') {
    *arg++ = '\0';
    while (*arg == ' ') ++arg;
  }
  const char* cmd = line_;
  Out o(out, cap);

  if (streq(cmd, "PING")) return o.s("OK PONG").end();

  if (streq(cmd, "STATUS")) {
    return o.s("OK state=").s(h_.running() ? "running" : "idle").s(" loaded=").u(s_.size()).s(" pulses=")
        .u(h_.emitted()).s(" width_ms=").u(s_.width_ms()).s(" bounce=").s(s_.bounce() ? "on" : "off").end();
  }

  if (streq(cmd, "STOP")) {
    h_.stop();
    return o.s("OK STOPPED pulses=").u(h_.emitted()).end();
  }

  if (streq(cmd, "LOAD")) {
    std::uint32_t n = 0;
    if (h_.running()) return o.s("ERR busy: STOP first").end();
    if (!parse_u32(arg, n) || n < 1 || n > kMaxPulses)
      return o.s("ERR LOAD needs a count 1..").u(kMaxPulses).end();
    s_.clear();
    load_expected_ = n;
    load_got_ = 0;
    return o.s("OK READY ").u(n).end();
  }

  if (streq(cmd, "PULSEWIDTH")) {
    std::uint32_t ms = 0;
    if (h_.running()) return o.s("ERR busy: STOP first").end();
    if (!parse_u32(arg, ms) || ms < 1 || ms > kMaxWidthMs)
      return o.s("ERR PULSEWIDTH needs whole milliseconds 1..").u(kMaxWidthMs).end();
    s_.set_width_ms(ms);
    return o.s("OK width_ms=").u(ms).end();
  }

  if (streq(cmd, "BOUNCE")) {
    if (h_.running()) return o.s("ERR busy: STOP first").end();
    if (streq(arg, "on")) {
      s_.set_bounce(true);
    } else if (streq(arg, "off")) {
      s_.set_bounce(false);
    } else {
      return o.s("ERR BOUNCE needs on or off").end();
    }
    return o.s("OK bounce=").s(s_.bounce() ? "on" : "off").end();
  }

  if (streq(cmd, "RUN")) {
    if (h_.running()) return o.s("ERR busy: already running").end();
    if (s_.size() == 0) return o.s("ERR nothing loaded").end();
    const std::int32_t bad = s_.first_conflict();
    if (bad >= 0)
      return o.s("ERR pulse ").u(static_cast<std::uint32_t>(bad))
          .s(" is followed too soon for this width/bounce; shorten PULSEWIDTH").end();
    if (!h_.start()) return o.s("ERR cannot start").end();
    return o.s("OK RUNNING pulses=").u(s_.size()).end();
  }

  return o.s("ERR unknown command").end();
}

}  // namespace pg
