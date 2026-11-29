#pragma once
// The platform-independent part of the nRF watchdog adapter: everything watchdog_nrf.cpp does
// except touching the chip. The chip (watchdog peripheral, reset cause, reboot, retained RAM) is
// reached through `WatchdogHal`, so the ztest on native_sim (tests/watchdog) runs this class
// against a fake that models expiry. Needs the Zephyr kernel (a work item), not the hardware.
#include <zephyr/kernel.h>

#include <cstdint>

#include "../watchdog.h"
#include "reset_logic.h"

namespace xbike::app::wdt {

constexpr std::uint32_t kTimeoutMs = 60000;  // S1: a hung app thread resets the chip within 60 s

struct WatchdogHal {
	// Hardware watchdog. install(): one channel with `timeout_ms`; setup(): start it, running in
	// sleep, paused while halted by a debugger. Both return 0 or -errno.
	int (*install)(std::uint32_t timeout_ms);
	int (*setup)();
	void (*feed)();
	// True when the peripheral is already counting (a soft reset or lockup does not stop it).
	bool (*running)();
	// Reloads a running peripheral without the driver having been set up (see reset_info()).
	void (*feed_running)();
	// Reset cause as hwinfo flags (reset_logic.h kCause*); clear drops it.
	std::uint32_t (*reset_cause)();
	void (*clear_reset_cause)();
	void (*reboot)();  // does not return on the target
	std::uint32_t (*uptime_s)();
	Retained *retained;  // the no-init RAM record
};

class WatchdogCore final : public Watchdog {
 public:
	explicit WatchdogCore(const WatchdogHal &hal);

	ResetInfo reset_info() override;
	int start() override;
	void feed() override;
	std::uint8_t consecutive_short_resets() override { return short_resets_; }

	// Fatal-error path: store the fingerprint, refresh the uptime, reboot. No allocation, no
	// logging, no flash. Safe from any context.
	void on_fatal(std::uint32_t reason, std::uint32_t pc, std::uint32_t lr);

	// Stops the 1 Hz uptime refresh (tests only: the firmware never destroys the adapter).
	void cancel_ticker();

 private:
	static void tick(k_work *work);
	void refresh_uptime();

	WatchdogHal hal_;
	struct TickCtx {  // standard layout: the work item first, so the callback finds `self`
		k_work_delayable work;
		WatchdogCore *self;
	};
	TickCtx tick_;
	std::uint8_t short_resets_ = 0;
	bool started_ = false;
};

} // namespace xbike::app::wdt
