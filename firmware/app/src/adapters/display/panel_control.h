#pragma once
// What the display thread does with the panel (docs/firmware-architecture.md 5.4, family D), without
// the thread: the power order, the frame conversion and what goes on the bus. Zephyr-free, so that
// the host tests (firmware/app/tests/host/test_panel_control.cpp) and the perf harness
// (firmware/app/tests/host/perf/) run exactly this code against recording fakes. The mailbox, the
// thread, the back-off and the logging stay in display_engine.h.
//
// Display thread only; not thread-safe.
#include <cstdint>

#include <xbike/ui_view.h>

#include "display_device.h"
#include "frame_convert.h"
#include "frame_regions.h"

namespace xbike::app::display {

// Bytes on the I2C bus for one device write of `data_bytes` (the SSD1306 driver of NCS v3.4.2,
// ssd1306_write_default: two i2c_burst_write_dt): the address byte, the control byte 0x00 and
// 8 addressing command bytes (0x20 0x00 0x21 c0 c1 0x22 p0 p1); then the address byte, the
// control byte 0x40 and the data. A whole frame: 10 + 2 + 1024 = 1036 bytes.
inline constexpr std::uint32_t kWriteOverheadBytes = 12;
inline constexpr std::uint32_t kTransactionsPerWrite = 2;
inline constexpr std::uint32_t write_bus_bytes(std::size_t data_bytes)
{
	return kWriteOverheadBytes + static_cast<std::uint32_t>(data_bytes);
}
// The power commands: blank / unblank = address, control, 0xAE or 0xAF; contrast = address,
// control, 0x81, value. One transaction each.
inline constexpr std::uint32_t kBlankBusBytes = 3;
inline constexpr std::uint32_t kContrastBusBytes = 4;

struct ControlConfig {
	std::uint8_t contrast_full;
	std::uint8_t contrast_dim;
	// Safety net: the whole panel is rewritten when it was last written whole this long ago
	// (a glitch that corrupted the panel RAM without a failed call cannot stay longer). 0 = never.
	std::uint32_t full_refresh_ms = 0;
	// A rectangle covering at least this share of the panel (permille) is sent as the whole panel
	// instead: it costs little more and counts as a full refresh. 0 = never.
	std::uint16_t promote_permille = 0;
	// The most data bytes one device write may carry (on the board: i2c1's zephyr,concat-buf-size
	// minus the control byte). Larger rectangles, the whole panel included, go out as several
	// writes of whole pages (frame_regions.h split_rows). Clamped to kDisplayWidth (one page
	// row: a band is never narrower than a page) .. kFramebufferBytes.
	std::uint16_t max_write_bytes = kFramebufferBytes;
};

// What one show() (or bring_up()) put on the bus, written or not.
struct Traffic {
	std::uint32_t writes = 0;     // device write() calls (kTransactionsPerWrite each)
	std::uint32_t bus_bytes = 0;  // write_bus_bytes() summed over those calls
};

enum class Shown : std::uint8_t {
	Full,     // the whole panel was written
	Partial,  // only the rectangle that changed was written (frame_regions.h)
	Skipped,  // the panel already shows exactly this frame: nothing was sent
	Failed,   // a write failed: the panel may show anything (see content_known())
};

class PanelControl {
 public:
	// The panel's power state as far as this code knows. Unknown: a power call failed.
	enum class Power : std::uint8_t { Unknown, Off, Dim, Full };

	PanelControl(DisplayDevice &device, const ControlConfig &config);

	// After device.start() succeeded: the driver's init ends with the display on, showing whatever
	// the RAM held at power-up. Blank it first, then clear the RAM, so the first wake never shows
	// garbage (D22).
	void bring_up();
	// Brings the panel to `target`: Off = blank; Dim / Full = contrast, then unblank if it was off
	// (a wake never flashes at the wrong brightness). false = a call failed; the power state is
	// then Unknown and the next apply_power() retries.
	bool apply_power(UiBrightness target);
	// Converts `frame` to page layout and writes what differs from what the panel shows: nothing
	// if it is the same picture, one rectangle over the changes (frame_regions.h) if the content
	// is known, the whole panel if it is not. `frame` is clobbered: its 1024 bytes are free once
	// converted and serve as the repack buffer of the rectangle.
	Shown show(Framebuffer &frame, std::int64_t now_ms);
	// If content_known() is false: rewrite the whole panel with shadow() (what it should show).
	// Full, Failed, or Skipped when the content is known (nothing to repair).
	Shown repair(std::int64_t now_ms);
	// Forget what the panel shows: the next show() writes the whole panel, and repair() is
	// wanted. This class calls it after every failed call (a bus recovery only follows one).
	void invalidate() { content_known_ = false; }
	// The panel RAM is believed to hold shadow(): the last write of the whole panel, and every
	// write since, succeeded, and no device call failed since.
	bool content_known() const { return content_known_; }
	// The next show() writes the whole panel: the content is not known, or the panel was woken
	// since the last write of the whole panel.
	bool whole_next() const { return !content_known_ || rewrite_on_wake_; }

	Power power() const { return power_; }
	// Counted over every device call. consecutive_errors() is 0 after any success.
	std::uint32_t errors() const { return errors_; }
	std::uint32_t consecutive_errors() const { return consecutive_errors_; }
	const char *last_failure() const { return last_failure_; }
	int last_rc() const { return last_rc_; }
	const Traffic &traffic() const { return traffic_; }  // of the last show() / bring_up()
	// What the panel shows (when the last write succeeded) or should show.
	const PageFrame &shadow() const { return shadow_; }

 private:
	bool check(int rc, const char *what);
	bool send(const Region &r, std::uint8_t *scratch);

	DisplayDevice &device_;
	ControlConfig config_;
	Power power_ = Power::Unknown;
	PageFrame shadow_{};
	bool content_known_ = false;
	bool rewrite_on_wake_ = false;
	std::int64_t now_ms_ = 0;        // of the show() in progress
	std::int64_t last_full_ms_ = 0;  // the last successful write of the whole panel
	Traffic traffic_{};
	std::uint32_t errors_ = 0;
	std::uint32_t consecutive_errors_ = 0;
	const char *last_failure_ = "";
	int last_rc_ = 0;
};

} // namespace xbike::app::display
