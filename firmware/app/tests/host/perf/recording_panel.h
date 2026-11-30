#pragma once
// A DisplayDevice for the host (firmware/app/src/adapters/display/display_device.h) that records
// every call, models the panel RAM and can fail calls: what the host tests of PanelControl and the
// perf harness run the real panel logic against. Measurement and tests only; never in the product.
#include <cstdint>
#include <cstring>
#include <vector>

#include "display/display_device.h"
#include "display/panel_control.h"

namespace xbike::perf {

using app::display::DisplayDevice;
using app::display::PageFrame;
using app::display::Region;

class RecordingPanel final : public DisplayDevice {
 public:
  enum class Op : std::uint8_t { Start, Write, BlankOn, BlankOff, Contrast };
  struct Call {
    Op op;
    Region region;  // Write only
    std::uint8_t arg;
    int rc;
  };

  int start() override { return record(Op::Start, {}, 0, 0); }
  // A successful write lands in ram. An injected failure of any call scribbles over the WHOLE
  // panel RAM (a glitch on the bus may have landed anywhere, a command byte taken as data may have
  // moved the address window): the logic must not trust any of it afterwards. A write outside the
  // panel or above the cap is a bug of the caller: -EINVAL / -ENOSPC, counted, RAM untouched.
  int write(const Region& r, const std::uint8_t* data) override {
    if (!r.valid() || data == nullptr) {
      ++invalid_writes;
      return record(Op::Write, r, 0, -22);
    }
    if (r.bytes() > max_write_bytes) {  // the TWIM concatenation buffer would not hold it
      ++oversize_writes;
      return record(Op::Write, r, 0, -28);
    }
    const int rc = record(Op::Write, r, 0, next_rc());
    if (rc == 0) {
      for (int p = 0; p < r.pages; ++p) {
        for (int c = 0; c < r.cols; ++c) {
          const std::size_t at = static_cast<std::size_t>((r.page0 + p) * kDisplayWidth + r.col0 + c);
          ram.bytes[at] = data[p * r.cols + c];
        }
      }
      ++writes_ok;
      data_bytes += r.bytes();
      bus_bytes += app::display::write_bus_bytes(r.bytes());
      transactions += app::display::kTransactionsPerWrite;
      if (r == app::display::kWholePanel) ++whole_panel_writes;
    }
    return rc;
  }
  int blanking_on() override {
    const int rc = record(Op::BlankOn, {}, 0, next_rc());
    if (rc == 0) lit = false;
    return rc;
  }
  int blanking_off() override {
    const int rc = record(Op::BlankOff, {}, 0, next_rc());
    if (rc == 0) lit = true;
    return rc;
  }
  int set_contrast(std::uint8_t c) override { return record(Op::Contrast, {}, c, next_rc()); }
  void recover() override { ++recovers; }

  // The board's limit: i2c1's zephyr,concat-buf-size minus the control byte (-ENOSPC above it).
  std::size_t max_write_bytes = kFramebufferBytes;
  // Failure injection: the next `fail_next` calls fail; the `fail_at`-th call from now (1 = the
  // next one) fails; each call fails with probability fail_permille / 1000 (deterministic
  // generator, seed `fail_seed`); every call fails while fail_all.
  int fail_next = 0;
  int fail_at = 0;
  std::uint32_t fail_permille = 0;
  std::uint32_t fail_seed = 1;
  bool fail_all = false;
  std::uint64_t injected = 0;

  std::vector<Call> calls;
  PageFrame ram{};
  bool lit = true;  // the driver's init ends with the display on
  std::uint64_t writes_ok = 0, data_bytes = 0, bus_bytes = 0, transactions = 0, whole_panel_writes = 0;
  std::uint64_t invalid_writes = 0, oversize_writes = 0, recovers = 0;

  bool shows(const PageFrame& f) const { return std::memcmp(ram.bytes, f.bytes, sizeof(f.bytes)) == 0; }

 private:
  int next_rc() {
    bool fail = fail_all;
    if (fail_next > 0) {
      --fail_next;
      fail = true;
    }
    if (fail_at > 0 && --fail_at == 0) fail = true;
    if (fail_permille != 0) {
      fail_seed = fail_seed * 1664525u + 1013904223u;
      if ((fail_seed >> 8) % 1000 < fail_permille) fail = true;
    }
    if (!fail) return 0;
    ++injected;
    for (std::size_t i = 0; i < sizeof(ram.bytes); ++i)
      ram.bytes[i] = static_cast<std::uint8_t>(0xA5 ^ (i * 31) ^ injected);
    return -5;
  }
  int record(Op op, const Region& r, std::uint8_t arg, int rc) {
    calls.push_back(Call{op, r, arg, rc});
    return rc;
  }
};

}  // namespace xbike::perf
