#pragma once
// Adapter `buttons`: UP on D1 (P0.03) and DOWN on D2 (P0.28), to GND, internal pull-ups, PORT/SENSE
// interrupt on both edges (docs/firmware-architecture.md 3.2, 3.3, 5.4). The adapter is
// buttons_gpio.cpp (FW3.5).
//
// Posts (from a per-pin settle timer: EventQueue::post_from_isr, K_NO_WAIT, never blocks):
//   ButtonEdge{button, pressed} once the line has been quiet for CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US
//   (5 ms) and only when the settled level differs from the last one posted, stamped with
//   now_ticks() of the burst's FIRST edge (taken first thing in the ISR); `pressed` is the logical
//   state (pin LOW). The level is never read inside the ISR (contact bounce, buttons_gpio.cpp). No
//   debounce here: the core debounces (3.4.1). A line chattering faster than the settle time (U30)
//   posts nothing until it is quiet. A button edge whose post failed is re-posted (the pin's
//   current level) from a work item about 50 ms later, repeatedly while posting keeps failing, so
//   the core never keeps a stale level; the core ignores a level it already has.
// Executes: no commands.
// Boot order: main() reads initial_state() once, before init() enables the interrupts and before
//   the Boot event, which carries it (a button held at power-up stays silent: U15, U16).
#include <xbike/button.h>

namespace xbike::app {

class EventQueue;

// The buttons as read once at boot.
struct ButtonsState {
	bool up_pressed = false;
	bool down_pressed = false;
};

class ButtonInput {
 public:
	// Configures the pins, reads them once. Called before the Boot event.
	virtual ButtonsState initial_state() = 0;
	// Enables the edge interrupts. Called after the Boot event. 0 or -errno.
	virtual int init(EventQueue &events) = 0;

 protected:
	~ButtonInput() = default;
};

// The implementation linked into this build (null stub until FW3.5).
ButtonInput &buttons_adapter();

} // namespace xbike::app
