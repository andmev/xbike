#pragma once
// Adapter `watchdog`: the 60 s hardware watchdog, reset reason, retained-RAM uptime of the
// previous boot, fault fingerprint (docs/firmware-architecture.md 3.3, 5.7, S1). Package FW2.8.
//
// Posts: nothing.
// Executes: no core command. The app thread calls feed() after every event and at least every
//   CONFIG_XBIKE_WDT_FEED_INTERVAL_MS while idle, so a stuck app thread resets the chip.
// Threading: reset_info() and start() run in main() before the app thread; feed() runs on the app
//   thread only.
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app {

struct ResetInfo {
	ResetReason reason = ResetReason::Unknown;
	std::uint32_t previous_uptime_s = 0;  // how long the previous boot ran (retained RAM)
	// Fault fingerprint stored by the fatal-error handler just before its reboot (5.7).
	// Valid only when fault_valid; zeros otherwise.
	bool fault_valid = false;
	std::uint32_t fault_pc = 0;
	std::uint32_t fault_lr = 0;
	std::uint32_t fault_reason = 0;  // Zephyr K_ERR_* value
};

class Watchdog {
 public:
	// Reads (and clears) RESETREAS and the retained record. Called once, early in main().
	virtual ResetInfo reset_info() = 0;
	// Starts the watchdog (60 s, keeps running in sleep). 0 or -errno.
	virtual int start() = 0;
	virtual void feed() = 0;
	// RESET-pin resets in a row that each ended a boot lasting 2..10 s (the "5 slow RESETs"
	// gesture, 5.5), as counted at this boot. Detection only: nothing acts on it yet. Valid after
	// reset_info(). 0 for the null stub.
	virtual std::uint8_t consecutive_short_resets() { return 0; }

 protected:
	~Watchdog() = default;
};

// The implementation linked into this build (null stub until FW2.8).
Watchdog &watchdog_adapter();

} // namespace xbike::app
