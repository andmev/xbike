#pragma once
// Adapter `reed`: the reed-switch input, GPIO PORT/SENSE interrupt (no GPIOTE IN channel)
// (docs/firmware-architecture.md 3.2, 3.3, 5.1). Package FW2.2.
//
// Posts (from the GPIO ISR: EventQueue::post_from_isr, K_NO_WAIT, never blocks):
//   ReedEdge{closed} with now_ticks() taken first thing in the ISR. `closed` is the logical
//   contact state: the adapter translates the line polarity (CONFIG_XBIKE_REED_PULLUP selects
//   wiring variant B with the internal pull-up). No debounce here: the core debounces.
// Executes: no commands.
// Threading: only the ISR touches the queue; nothing runs on the app thread.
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

} // namespace xbike::app
