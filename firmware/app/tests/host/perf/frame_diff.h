#pragma once
// What changed between two consecutive frames in the SSD1306 page layout (display/frame_convert.h),
// and what each way of sending a frame costs on the I2C bus. Measurement only (docs/perf-ledger.md):
// part of the host perf harness, never linked into the product image. Zephyr-free.
//
// Bus cost model (the SSD1306 driver of NCS v3.4.2, drivers/display/ssd1306.c, horizontal addressing):
//   today, one display_write of the whole panel =
//     transaction 1 (ssd1306_write_default, i2c_burst_write_dt): address byte + control byte 0x00 +
//                    SET_MEM_ADDRESSING_MODE (0x20, 0x00) + SET_COLUMN (0x21, start, end) +
//                    SET_PAGE (0x22, start, end)                            = 1 + 1 + 8 = 10 bytes
//     transaction 2: address byte + control byte 0x40 + 1024 data bytes     = 1 + 1 + 1024 = 1026 bytes
//   = 1036 bytes in two transactions. (DisplayPower: contrast 0x81 v = 4 bytes, blank 0xAE/0xAF = 3.)
//   A partial write of one rectangle (pages p0..p1, columns c0..c1) has the same two transactions with
//   (p1 - p0 + 1) * (c1 - c0 + 1) data bytes. The per-page strategy sends one such pair per changed
//   page, covering that page's first to last changed column.
// Every byte on the wire is 9 bit times (8 data + ACK); START and STOP add about 2 bit times per
// transaction, counted with the address byte as kTransactionBitOverhead.
#include <cstddef>
#include <cstdint>

#include "display/frame_convert.h"

namespace xbike::perf {

using xbike::app::display::kPages;
using xbike::app::display::PageFrame;

inline constexpr int kCmdTransactionBytes = 10;      // address + control + 0x20 0x00 0x21 c0 c1 0x22 p0 p1
inline constexpr int kDataTransactionOverhead = 2;   // address + control 0x40
inline constexpr int kFullFrameBusBytes =
    kCmdTransactionBytes + kDataTransactionOverhead + static_cast<int>(kFramebufferBytes);  // 1036
inline constexpr int kFullFrameTransactions = 2;
inline constexpr int kBitsPerByte = 9;
inline constexpr int kTransactionBitOverhead = 2;  // START + STOP, in SCL periods (approximate)

struct FrameDiff {
  int pages = 0;          // pages with at least one changed byte (0..8)
  int runs = 0;           // maximal runs of changed columns, summed over the changed pages
  int changed_bytes = 0;  // page bytes (8-pixel column slices) that differ
  int span_bytes = 0;     // sum over changed pages of (last changed column - first changed column + 1)
  int bbox_bytes = 0;     // one rectangle over every change: pages x columns
};

inline FrameDiff diff_frames(const PageFrame& a, const PageFrame& b) {
  FrameDiff d;
  int first_page = -1, last_page = -1, min_col = kDisplayWidth, max_col = -1;
  for (int p = 0; p < kPages; ++p) {
    int first = -1, last = -1;
    bool in_run = false;
    for (int x = 0; x < kDisplayWidth; ++x) {
      const std::size_t i = static_cast<std::size_t>(p * kDisplayWidth + x);
      const bool changed = a.bytes[i] != b.bytes[i];
      if (changed) {
        ++d.changed_bytes;
        if (first < 0) first = x;
        last = x;
        if (!in_run) ++d.runs;
      }
      in_run = changed;
    }
    if (first >= 0) {
      ++d.pages;
      d.span_bytes += last - first + 1;
      if (first_page < 0) first_page = p;
      last_page = p;
      if (first < min_col) min_col = first;
      if (last > max_col) max_col = last;
    }
  }
  if (first_page >= 0) d.bbox_bytes = (last_page - first_page + 1) * (max_col - min_col + 1);
  return d;
}

// Bytes and transactions on the bus for one frame, per strategy. An unchanged frame costs nothing
// in the partial strategies (they would skip it); today it costs a full frame.
struct BusCost {
  int bytes = 0;
  int transactions = 0;
};

inline BusCost cost_full() { return {kFullFrameBusBytes, kFullFrameTransactions}; }

inline BusCost cost_per_page(const FrameDiff& d) {
  return {d.pages * (kCmdTransactionBytes + kDataTransactionOverhead) + d.span_bytes, 2 * d.pages};
}

inline BusCost cost_bbox(const FrameDiff& d) {
  if (d.pages == 0) return {0, 0};
  return {kCmdTransactionBytes + kDataTransactionOverhead + d.bbox_bytes, 2};
}

// Wire time in microseconds at `scl_hz`, without the driver's own time between transactions.
inline double wire_us(const BusCost& c, double scl_hz = 400000.0) {
  const double bits = static_cast<double>(c.bytes) * kBitsPerByte +
                      static_cast<double>(c.transactions) * kTransactionBitOverhead;
  return bits * 1e6 / scl_hz;
}

}  // namespace xbike::perf
