#pragma once
// Adapter `power`: P0.14, battery SAADC (AIN7), USB/charge status, System OFF
// (docs/firmware-architecture.md 3.2, 5.6). Package FW2.5.
//
// Posts (from its sampling work item, thread context: EventQueue::post):
//   BatterySample{millivolts, usb_present, charging}  (reply to SampleBattery)
// Executes (always called on the app thread, or main before it starts):
//   SampleBattery -> sample_battery, EnterLowBattery -> enter_low_battery
// Threading: sample_battery() starts a measurement (radio quiet) and returns; the result arrives
//   later as a BatterySample event. enter_low_battery() does not return on the board.
// Boot order (5.6) is fixed by main(): init_early() is the first call of main (P0.14 output LOW),
//   measure_boot() comes before any radio, init() after the Boot event.
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app {

class EventQueue;

// Battery state measured at boot, before any radio (5.6). Goes into the Boot event.
struct BootPower {
	std::uint16_t battery_mv = 0;
	bool usb_present = false;
	bool charging = false;
};

class Power {
 public:
	// FIRST line of main(): P0.14 output LOW (never HIGH, never floating), QSPI flash power-down.
	virtual void init_early() = 0;
	// Blocking battery measurement with the radio still off.
	virtual BootPower measure_boot() = 0;
	// Prepares asynchronous sampling. 0 or -errno.
	virtual int init(EventQueue &events) = 0;

	virtual void sample_battery() = 0;
	virtual void enter_low_battery() = 0;  // radio off, System OFF; wakes only by USB or RESET

 protected:
	~Power() = default;
};

// The implementation linked into this build (null stub until FW2.5).
Power &power_adapter();

} // namespace xbike::app
