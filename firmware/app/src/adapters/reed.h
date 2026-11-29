#pragma once
// Adapter `reed`: the reed-switch input, GPIO PORT/SENSE interrupt (no GPIOTE IN channel)
// (docs/firmware-architecture.md 3.2, 3.3, 5.1). Package FW2.2.
//
// Posts (from the GPIO ISR: EventQueue::post_from_isr, K_NO_WAIT, never blocks):
//   ReedEdge{closed} with now_ticks() taken first thing in the ISR. `closed` is the logical
//   contact state: the adapter translates the line polarity. No debounce here: the core debounces.
//   With CONFIG_XBIKE_REED_PULLUP=y (the device's own pull-up, FW3.15) also, from a k_timer
//   expiry (ISR context): ReedEdge{false} stamped with the sample's time when a parked line is
//   found open again, and ReedEdge{true} if it is already closed once the interrupt is back.
// Executes: no commands.
// Threading: only interrupts (the GPIO ISR, the pull-up k_timer) touch the queue; nothing runs on
// the app thread.
namespace xbike::app {

class EventQueue;

class Reed {
 public:
	// Configures the pin and enables the edge interrupt. Called after the Boot event. 0 or -errno.
	virtual int init(EventQueue &events) = 0;

 protected:
	~Reed() = default;
};

// The implementation linked into this build (null stub until FW2.2).
Reed &reed_adapter();

#if defined(CONFIG_ZTEST)
// Test seam, simulator builds only: reed_gpio.cpp calls it (ISR context, under irq_lock) after a
// parked line read open and right before the edge interrupt is re-enabled, i.e. inside the window
// the catch-up re-read covers. Weak and empty unless a test defines it (tests/reed).
void reed_test_before_rearm();
#endif

} // namespace xbike::app
