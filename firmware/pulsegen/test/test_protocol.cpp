#include <string>
#include <vector>

#include "pg_protocol.h"
#include "third_party/doctest.h"

using namespace pg;

namespace {

struct FakeHost : Host {
  bool is_running = false;
  bool allow_start = true;
  std::uint32_t count = 0;
  int starts = 0, stops = 0;
  bool running() override { return is_running; }
  bool start() override {
    if (!allow_start) return false;
    ++starts;
    is_running = true;
    count = 0;
    return true;
  }
  void stop() override {
    ++stops;
    is_running = false;
  }
  std::uint32_t emitted() override { return count; }
};

struct Rig {
  Schedule s;
  FakeHost h;
  Protocol p{s, h};
  // Send text; return all replies concatenated.
  std::string send(const std::string& text) {
    std::string r;
    char buf[kReplyMax];
    for (char c : text) {
      std::size_t n = p.feed(static_cast<std::uint8_t>(c), buf, sizeof buf);
      r.append(buf, n);
    }
    return r;
  }
};

}  // namespace

TEST_CASE("PING and unknown commands") {
  static Rig r;
  CHECK(r.send("PING\n") == "OK PONG\n");
  CHECK(r.send("PING\r\n") == "OK PONG\n");
  CHECK(r.send("\n\r\n") == "");
  CHECK(r.send("FROB 1\n") == "ERR unknown command\n");
  CHECK(r.send("ping\n") == "ERR unknown command\n");
}

TEST_CASE("PULSEWIDTH and BOUNCE") {
  static Rig r;
  CHECK(r.send("PULSEWIDTH 5\n") == "OK width_ms=5\n");
  CHECK(r.s.width_ms() == 5);
  CHECK(r.send("PULSEWIDTH 0\n").rfind("ERR", 0) == 0);
  CHECK(r.send("PULSEWIDTH 1001\n").rfind("ERR", 0) == 0);
  CHECK(r.send("PULSEWIDTH abc\n").rfind("ERR", 0) == 0);
  CHECK(r.send("PULSEWIDTH\n").rfind("ERR", 0) == 0);
  CHECK(r.send("PULSEWIDTH 99999999999\n").rfind("ERR", 0) == 0);
  CHECK(r.s.width_ms() == 5);
  CHECK(r.send("BOUNCE on\n") == "OK bounce=on\n");
  CHECK(r.s.bounce());
  CHECK(r.send("BOUNCE  off\n") == "OK bounce=off\n");
  CHECK_FALSE(r.s.bounce());
  CHECK(r.send("BOUNCE maybe\n").rfind("ERR", 0) == 0);
}

TEST_CASE("LOAD, RUN, STATUS, STOP happy path") {
  static Rig r;
  CHECK(r.send("LOAD 3\n") == "OK READY 3\n");
  CHECK(r.p.loading());
  CHECK(r.send("0\n") == "");
  CHECK(r.send("1000\n") == "");
  CHECK(r.send("70000\n") == "OK LOADED 3\n");
  CHECK_FALSE(r.p.loading());
  CHECK(r.send("STATUS\n") == "OK state=idle loaded=3 pulses=0 width_ms=20 bounce=off\n");
  CHECK(r.send("RUN\n") == "OK RUNNING pulses=3\n");
  CHECK(r.h.starts == 1);
  r.h.count = 2;
  CHECK(r.send("STATUS\n") == "OK state=running loaded=3 pulses=2 width_ms=20 bounce=off\n");
  CHECK(r.send("RUN\n").rfind("ERR busy", 0) == 0);
  CHECK(r.send("LOAD 1\n").rfind("ERR busy", 0) == 0);
  CHECK(r.send("PULSEWIDTH 3\n").rfind("ERR busy", 0) == 0);
  CHECK(r.send("BOUNCE on\n").rfind("ERR busy", 0) == 0);
  CHECK(r.send("STOP\n") == "OK STOPPED pulses=2\n");
  CHECK(r.h.stops == 1);
  CHECK(r.send("STOP\n") == "OK STOPPED pulses=2\n");  // idempotent
}

TEST_CASE("LOAD errors abort the load and clear the buffer") {
  static Rig r;
  CHECK(r.send("LOAD 0\n").rfind("ERR", 0) == 0);
  CHECK(r.send("LOAD 16385\n").rfind("ERR", 0) == 0);
  CHECK(r.send("LOAD x\n").rfind("ERR", 0) == 0);
  CHECK_FALSE(r.p.loading());

  CHECK(r.send("LOAD 3\n10\n") == "OK READY 3\n");
  CHECK(r.send("10\n") == "ERR load line 2: not strictly increasing, load aborted\n");
  CHECK_FALSE(r.p.loading());
  CHECK(r.s.size() == 0);

  CHECK(r.send("LOAD 3\n") == "OK READY 3\n");
  CHECK(r.send("12x\n") == "ERR load line 1: not a number, load aborted\n");
  CHECK(r.send("LOAD 2\n") == "OK READY 2\n");
  CHECK(r.send("4294967296\n").rfind("ERR load line 1: not a number", 0) == 0);  // > uint32
  CHECK(r.send("LOAD 2\n4294967295\n") == "OK READY 2\n");
  CHECK(r.send("-5\n").rfind("ERR load line 2", 0) == 0);
  CHECK(r.send("RUN\n") == "ERR nothing loaded\n");
}

TEST_CASE("empty lines inside a load are ignored; long line is an error") {
  static Rig r;
  CHECK(r.send("LOAD 2\n1\n\n2\n") == "OK READY 2\nOK LOADED 2\n");
  CHECK(r.send("LOAD 2\n") == "OK READY 2\n");
  std::string longline(200, '7');
  CHECK(r.send(longline + "\n") == "ERR line too long\n");
  CHECK_FALSE(r.p.loading());
  CHECK(r.send(longline + "\n") == "ERR line too long\n");
  CHECK(r.send("PING\n") == "OK PONG\n");  // parser recovered
}

TEST_CASE("LOAD with the maximum count and a re-LOAD replaces the old schedule") {
  static Rig r;
  r.send("LOAD 2\n1\n2\n");
  CHECK(r.s.size() == 2);
  std::string cmd = "LOAD 12000\n";
  for (std::uint32_t i = 0; i < 12000; ++i) cmd += std::to_string(i * 2000) + "\n";
  CHECK(r.send(cmd) == "OK READY 12000\nOK LOADED 12000\n");
  CHECK(r.s.size() == 12000);
  CHECK(r.send("RUN\n") == "OK RUNNING pulses=12000\n");
}

TEST_CASE("RUN refuses a width that does not fit the gaps, and a host that cannot start") {
  static Rig r;
  r.send("LOAD 3\n0\n300\n100000\n");  // 300 ticks = 9 ms gap
  std::string e = r.send("RUN\n");
  CHECK(e.rfind("ERR pulse 0 is followed too soon", 0) == 0);
  CHECK(r.h.starts == 0);
  r.send("PULSEWIDTH 5\n");  // 164 ticks, fits
  r.h.allow_start = false;
  CHECK(r.send("RUN\n") == "ERR cannot start\n");
  r.h.allow_start = true;
  CHECK(r.send("RUN\n") == "OK RUNNING pulses=3\n");
}

TEST_CASE("run finishing by itself returns the status to idle and allows RUN again") {
  static Rig r;
  r.send("LOAD 1\n5\n");
  r.send("RUN\n");
  r.h.count = 1;
  r.h.is_running = false;  // the hardware side ran out of pulses
  CHECK(r.send("STATUS\n") == "OK state=idle loaded=1 pulses=1 width_ms=20 bounce=off\n");
  CHECK(r.send("RUN\n") == "OK RUNNING pulses=1\n");
  CHECK(r.h.count == 0);
}

TEST_CASE("reply buffer is never overrun") {
  static Rig r;
  char tiny[8];
  std::string cmd = "STATUS\n";
  std::size_t n = 0;
  for (char c : cmd) n = r.p.feed(static_cast<std::uint8_t>(c), tiny, sizeof tiny);
  CHECK(n <= sizeof tiny);
  CHECK(tiny[n] == '\0');
  char one[1];
  for (char c : cmd) n = r.p.feed(static_cast<std::uint8_t>(c), one, 1);
  CHECK(n == 0);
}
