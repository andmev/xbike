#pragma once
// The seam between the display adapter's logic (panel_control.h: power order, what to write;
// display_engine.h: mailbox, thread, back-off) and the panel itself. On the board: zephyr_panel.h
// (Zephyr display API -> SSD1306 driver -> i2c1). In the simulator and host tests: fakes.
// Zephyr-free.
//
// Every call is made on the display thread only and may block for as long as the bus takes (on the
// board each bus transaction is bounded by CONFIG_I2C_NRFX_TRANSFER_TIMEOUT). 0 or -errno.
#include <cstddef>
#include <cstdint>

#include "frame_convert.h"

namespace xbike::app::display {

// A rectangle of the controller's RAM in page layout: pages page0 .. page0 + pages - 1 (8 rows
// each), columns col0 .. col0 + cols - 1. What the SSD1306 driver accepts from display_write():
// any column window, rows in whole pages (y and height multiples of 8), pitch = width.
struct Region {
	std::uint8_t page0 = 0;
	std::uint8_t pages = 0;
	std::uint8_t col0 = 0;
	std::uint8_t cols = 0;

	constexpr std::size_t bytes() const { return static_cast<std::size_t>(pages) * cols; }
	constexpr bool valid() const
	{
		return pages > 0 && cols > 0 && page0 + pages <= kPages && col0 + cols <= kDisplayWidth;
	}
	constexpr bool operator==(const Region &o) const
	{
		return page0 == o.page0 && pages == o.pages && col0 == o.col0 && cols == o.cols;
	}
};

inline constexpr Region kWholePanel{0, static_cast<std::uint8_t>(kPages), 0,
				    static_cast<std::uint8_t>(kDisplayWidth)};

class DisplayDevice {
 public:
	// Brings the controller up (on the board: the deferred SSD1306 driver init). A failure means
	// "no display" (D1): the adapter disables itself and calls start() again every back-off time
	// (and idle() in between) until it succeeds; no other call is made before that.
	virtual int start() = 0;
	// Writes `r` (r.valid()) from `data`: r.pages rows of r.cols bytes, one after the other, in
	// page layout (frame_convert.h). On the SSD1306 one call is two I2C transactions (the
	// addressing commands, then the data).
	virtual int write(const Region &r, const std::uint8_t *data) = 0;
	virtual int blanking_on() = 0;   // display off (sleep)
	virtual int blanking_off() = 0;  // display on
	virtual int set_contrast(std::uint8_t contrast) = 0;
	// After repeated errors, before the back-off pause: try to free a stuck bus.
	virtual void recover() {}
	// Nothing to do until the next request: let the bus sleep. The next call wakes it.
	virtual void idle() {}

 protected:
	~DisplayDevice() = default;
};

} // namespace xbike::app::display
