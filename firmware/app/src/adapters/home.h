#pragma once
// Adapter `home`: Matter over Thread, the Thermostat endpoint Apple Home shows
// (docs/firmware-architecture.md appendix A.1, A.2). Only in the full build: everything that uses it is
// compiled under CONFIG_XBIKE_MATTER; the ble_only build neither links nor calls it.
//
// Posts (from the CHIP thread, thread context: EventQueue::post):
//   HomeSetpointWritten{centi_degrees, source}, HomeModeWritten{mode},
//   ThreadState{Detached|Attached}, MatterState{phase}
// Executes (always called on the app thread):
//   StartMatter -> start_matter, ReportHomeSetpoint -> report_setpoint,
//   ReportHomeMode -> report_mode, ReportHomeLocalTemperature -> report_local_temperature
// Threading: the app thread must never touch CHIP data directly. Each command method only
//   schedules the attribute write onto the CHIP thread (SystemLayer().ScheduleLambda) and returns.
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app {

class EventQueue;

class Home {
 public:
	// Prepares the adapter (no radio yet: Matter starts on the StartMatter command). 0 or -errno.
	virtual int init(EventQueue &events) = 0;

	virtual void start_matter() = 0;
	virtual void report_setpoint(std::int16_t centi_degrees) = 0;
	virtual void report_mode(std::uint8_t mode) = 0;
	virtual void report_local_temperature(std::int16_t centi_degrees) = 0;

 protected:
	~Home() = default;
};

// The implementation linked into this build (null stub until the Matter package).
Home &home_adapter();

} // namespace xbike::app
