#pragma once
// Adapter `buttons`: UP on D1 (P0.03) and DOWN on D2 (P0.28), to GND, internal pull-ups, PORT/SENSE
// interrupt on both edges (docs/firmware-architecture.md 3.2, 3.3, 5.4). The real adapter is
// package FW3.5; until then buttons_null.cpp stands in.
//
// Posts (from the GPIO ISR: EventQueue::post_from_isr, K_NO_WAIT, never blocks):
//   ButtonEdge{button, pressed} with now_ticks() taken first thing in the ISR; `pressed` is the
//   logical state (pin LOW). No debounce here: the core debounces (3.4.1). Planned (U30): after an
//   edge the pin's interrupt is masked for 5 ms, so a noisy button posts at most ~200 events/s.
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
