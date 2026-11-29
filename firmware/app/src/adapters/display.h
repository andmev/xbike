#pragma once
// Adapter `display`: the 128 x 64 SSD1306 OLED on i2c1 (docs/firmware-architecture.md 3.2, 3.3,
// 5.4). The real adapter is package FW3.6; until then display_null.cpp stands in.
//
// Posts: nothing. Display errors never come back to the core (3.2): the adapter counts them.
// Executes (always called on the app thread):
//   DisplayFrame -> write_frame(core.framebuffer()), DisplayPower{Off|Dim|Full} -> set_power
// Threading: both calls return at once. write_frame copies the 1024 bytes (row-major, 16 bytes per
//   row, MSB = leftmost pixel; ui_view.h) into a one-slot mailbox and the display thread writes the
//   newest frame; the frame reference is valid only during the call. set_power likewise replaces
//   the pending power state. Nothing here may wait for the I2C bus (3.3, D5-D8).
// Start: init() leaves the panel asleep (Off); the core sends DisplayPower before the first frame.
// Shutdown (D14): before System OFF and before the bootloader restart, the app thread calls
//   wait_idle() so that the DisplayPower{Off} just queued reaches the panel (the app thread is
//   cooperative: without the wait the display thread would never run before the CPU stops).
#include <cstdint>

#include <xbike/ui_view.h>

namespace xbike::app {

class Display {
 public:
	// Prepares the panel and the display thread. An absent display is not an error for the
	// device (D1): the adapter disables itself. 0 or -errno (logged only).
	virtual int init() = 0;
	virtual void write_frame(const Framebuffer &frame) = 0;
	virtual void set_power(UiBrightness level) = 0;
	// Blocks the caller until every queued request is applied and the bus is asleep, at most
	// `timeout_ms`. true = done (or no display: returns at once); false = timeout (a slow or
	// failing bus): the caller goes on anyway, a shutdown is never held up longer than this.
	virtual bool wait_idle(std::int32_t timeout_ms) = 0;

 protected:
	~Display() = default;
};

// The implementation linked into this build (null stub until FW3.6).
Display &display_adapter();

} // namespace xbike::app
