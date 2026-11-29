#pragma once
// The seam between the display adapter's logic (display_engine.h: mailbox, thread, power order,
// back-off) and the panel itself. On the board: zephyr_panel.h (Zephyr display API -> SSD1306 driver
// -> i2c1). In the simulator tests: a fake. Zephyr-free.
//
// Every call is made on the display thread only and may block for as long as the bus takes (on the
// board each bus transaction is bounded by CONFIG_I2C_NRFX_TRANSFER_TIMEOUT). 0 or -errno.
#include <cstdint>

#include "frame_convert.h"

namespace xbike::app::display {

class DisplayDevice {
 public:
	// Brings the controller up (on the board: the deferred SSD1306 driver init). A failure means
	// "no display" (D1): the adapter disables itself and never calls the device again.
	virtual int start() = 0;
	virtual int write(const PageFrame &frame) = 0;  // a full frame, page layout
	virtual int blanking_on() = 0;                   // display off (sleep)
	virtual int blanking_off() = 0;                  // display on
	virtual int set_contrast(std::uint8_t contrast) = 0;
	// After repeated errors, before the back-off pause: try to free a stuck bus.
	virtual void recover() {}
	// Nothing to do until the next request: let the bus sleep. The next call wakes it.
	virtual void idle() {}

 protected:
	~DisplayDevice() = default;
};

} // namespace xbike::app::display
