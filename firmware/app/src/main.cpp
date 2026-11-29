// Xbike bridge: start order (docs/firmware-architecture.md 3.3, 5.6, 5.7).
//
//   1. P0.14 LOW                       power.init_early()   first line, before anything else
//   2. reset reason, previous uptime    watchdog.reset_info()
//   3. battery measured, radio off      power.measure_boot()
//   4. persisted state                  store.load()
//   5. Boot event, handled right here   AppThread::handle(Boot): < 3.30 V -> EnterLowBattery,
//                                       System OFF, the radio never starts
//   6. watchdog, adapters (radio last)  watchdog.start(), power/reed/ble[/home].init()
//   7. the app thread                   AppThread::start(): from now on it alone owns AppCore
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <xbike/app_core.h>

#include "adapters/ble_cycling.h"
#include "adapters/home.h"
#include "adapters/led.h"
#include "adapters/power.h"
#include "adapters/reed.h"
#include "adapters/store.h"
#include "adapters/store/diag_snapshot.h"
#include "adapters/watchdog.h"
#include "app_thread.h"
#include "event_queue.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

using namespace xbike;
using namespace xbike::app;

int main(void)
{
	// ---- 1. HOOK (FW2.5): P0.14 output LOW. Nothing may run before this line. -------------
	Power &power = power_adapter();
	power.init_early();

	// ---- 2. HOOK (FW2.8): reset reason and retained uptime of the previous boot. ----------
	Watchdog &watchdog = watchdog_adapter();
	const ResetInfo reset = watchdog.reset_info();

	// ---- 3. HOOK (FW2.5): battery measured BEFORE any radio starts (5.6). -----------------
	const BootPower boot_power = power.measure_boot();

	// ---- 4. Persisted state (FW2.7). Defaults on any error (S4). --------------------------
	Store &store = store_adapter();
	const StoredState stored = store.load();
	if (stored.flags != 0) {  // S4: defaults were used; there is no journal record type for it yet
		LOG_WRN("store: load flags 0x%02x (defaults used)", stored.flags);
	}

	// ---- 5. Boot event, handled on this thread: the app thread does not exist yet. --------
	Leds &led = led_adapter();
	led.init();
	static AppCore core;
	Adapters adapters;
	adapters.ble = &ble_cycling_adapter();
	adapters.store = &store;
	adapters.led = &led;
	adapters.power = &power;
	adapters.watchdog = &watchdog;
#if defined(CONFIG_XBIKE_MATTER)
	adapters.home = &home_adapter();
#endif
	static AppThread app(core, event_queue(), adapters);
	app.init();
	// ---- Diagnostics providers (FW2.7): reset reason, counters and the journal, as snapshots. ----
	diag_snapshot_install(static_cast<std::uint8_t>(reset.reason));
	app.set_post_handler(diag_snapshot_publish);
	app.handle(Event::of(now_ticks(), make_boot(reset, boot_power, stored)));
	if (core.state() == DeviceState::LowBattery) {
		// EnterLowBattery was executed and normally never returns. If it does, keep the radio
		// off and do nothing else: this boot is over.
		LOG_ERR("low battery at boot: radio stays off");
		return 0;
	}

	// ---- 6. Watchdog, then adapters; the radio comes last. -------------------------------
	watchdog.start();
	power.init(event_queue());
	reed_adapter().init(event_queue());
	adapters.ble->init(event_queue());
#if defined(CONFIG_XBIKE_MATTER)
	adapters.home->init(event_queue());  // Matter itself starts on the StartMatter command
#endif

	// ---- 7. The app thread. main() returns; its thread ends. -----------------------------
	app.start();
	LOG_INF("xbike: running, %s", IS_ENABLED(CONFIG_XBIKE_MATTER) ? "full" : "ble_only");
	return 0;
}
