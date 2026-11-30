#pragma once
// Adapter `grip`: the grip board on the handlebar (header "+ E O -"), used as a touch sensor (FW3.13, FW3.14).
// O -> D6 = P1.11, E -> D7 = P1.12; pins from the devicetree node `xbike_grip` (boards/xiao_ble.overlay).
//
// Posts (from the GPIO ISR: EventQueue::post_from_isr, K_NO_WAIT, never blocks):
//   GripEdge{low} with now_ticks() taken first thing in the ISR; `low` is the level of O as read. Only while the
//   board is powered. No logging in the ISR.
// Executes (on the app thread): GripPower{on} -> set_power(on). On: E (D7) driven HIGH, then the internal pull-up
//   on O (D6) and its both-edge interrupt. Off: the interrupt off first, then the pull-up off, then E LOW. The core
//   sends on exactly while ACTIVE, so nothing about the grips costs current or wake-ups while idle.
// Nothing the adapter sees leaves the device: it posts edges into the core and nothing else.
// CONFIG_XBIKE_GRIP=n (or CONFIG_XBIKE_PULSE_PROBE=y, which shares the pins) links grip_null.cpp instead.
namespace xbike::app {

class EventQueue;

class Grip {
 public:
	// Configures the pins (board off: E LOW, O an input without pull or interrupt). Called after the Boot
	// event. 0 or -errno (logged only: the device works without the grips).
	virtual int init(EventQueue &events) = 0;
	virtual void set_power(bool on) = 0;

 protected:
	~Grip() = default;
};

// The implementation linked into this build.
Grip &grip_adapter();

} // namespace xbike::app
