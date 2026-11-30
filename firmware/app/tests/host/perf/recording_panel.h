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
  // A successful write lands in ram; a failed one fills its region with garbage (a transfer cut
  // anywhere: the panel may then show anything there). A write outside the panel is a bug of the
  // caller: -EINVAL, and it is counted.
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
    for (int p = 0; p < r.pages; ++p) {
      for (int c = 0; c < r.cols; ++c) {
        const std::size_t at = static_cast<std::size_t>((r.page0 + p) * kDisplayWidth + r.col0 + c);
        ram.bytes[at] = rc == 0 ? data[p * r.cols + c] : static_cast<std::uint8_t>(0xA5 ^ (p * 31 + c));
      }
    }
    if (rc == 0) {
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
  // Failure injection: the next `fail_next` calls fail; or every call while fail_all.
  int fail_next = 0;
  bool fail_all = false;

  std::vector<Call> calls;
  PageFrame ram{};
  bool lit = true;  // the driver's init ends with the display on
  std::uint64_t writes_ok = 0, data_bytes = 0, bus_bytes = 0, transactions = 0, whole_panel_writes = 0;
  std::uint64_t invalid_writes = 0, oversize_writes = 0, recovers = 0;

  bool shows(const PageFrame& f) const { return std::memcmp(ram.bytes, f.bytes, sizeof(f.bytes)) == 0; }

 private:
  int next_rc() {
    if (fail_all) return -5;
    if (fail_next > 0) {
      --fail_next;
      return -5;
    }
    return 0;
  }
  int record(Op op, const Region& r, std::uint8_t arg, int rc) {
    calls.push_back(Call{op, r, arg, rc});
    return rc;
  }
};

}  // namespace xbike::perf
