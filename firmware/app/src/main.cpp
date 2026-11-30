// Xbike bridge: start order (docs/firmware-architecture.md 3.3, 5.6, 5.7).
//
//   1. P0.14 LOW                       power.init_early()   first line, before anything else
//   2. reset reason, previous uptime    watchdog.reset_info()
//   3. battery measured, radio off      power.measure_boot()
//   4. persisted state                  store.load()
//   5. Boot event, handled right here   buttons read once, display.init() (panel asleep), then
//                                       AppThread::handle(Boot): < 3.30 V -> EnterLowBattery,
//                                       System OFF, the radio never starts
//   6. watchdog, adapters (radio last)  watchdog.start(), power/reed/grip/buttons/ble[/home].init()
//   7. the app thread                   AppThread::start(): from now on it alone owns AppCore
#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/printk.h>

#include <xbike/app_core.h>

#include "adapters/ble/ble_address.h"
#include "adapters/ble_cycling.h"
#include "adapters/bootloader.h"
#include "adapters/buttons.h"
#include "adapters/display.h"
#include "adapters/display/display_stats.h"
#include "adapters/grip.h"
#include "adapters/home.h"
#include "adapters/led.h"
#include "adapters/power.h"
#include "adapters/reed.h"
#include "adapters/store.h"
#include "adapters/store/diag_snapshot.h"
#include "adapters/watchdog.h"
#include "app_thread.h"
#include "event_queue.h"
#include "perf_stats.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

using namespace xbike;
using namespace xbike::app;

namespace {

// The boot facts that matter when the first boot messages were dropped (the host opens the USB
// console late). Filled during main(); logged as one block of two lines 5 s after boot and then
// every 60 s in debug-class builds (debug and bench), so it is always in the part of the log the
// host sees. Line 1: firmware, reset, crash, store, battery, the Bluetooth address from the stack;
// line 2: display state and counters, the DIS serial, the controller's TX power.
struct BootSummary {
	ResetReason reason = ResetReason::Unknown;
	std::uint32_t previous_uptime_s = 0;
	std::uint8_t short_resets = 0;
	bool fault_valid = false;
	std::uint32_t fault_pc = 0, fault_lr = 0, fault_reason = 0;
	std::uint8_t store_flags = 0;
	std::uint8_t restored_level = 0;
	BootPower power;
	char address[BT_ADDR_LE_STR_LEN] = "unknown";
};
BootSummary g_boot;

const char *reset_name(ResetReason r)
{
	switch (r) {
	case ResetReason::PowerOn: return "power-on";
	case ResetReason::Pin: return "pin";
	case ResetReason::Software: return "software";
	case ResetReason::Watchdog: return "watchdog";
	case ResetReason::Fault: return "fault";
	case ResetReason::WakeUp: return "wake-up";
	case ResetReason::Unknown: break;
	}
	return "unknown";
}

#if defined(CONFIG_XBIKE_DEBUG_BUILD)
const char *display_state(const DisplayStats &d)
{
	return !d.disabled ? "found" : d.searching ? "not found" : "disabled";
}
#endif

void log_boot_summary(k_work *work)
{
#if defined(CONFIG_XBIKE_DEBUG_BUILD)
	// The address as the stack has it now (not only the copy taken at boot).
	bt_addr_le_t ids[CONFIG_BT_ID_MAX];
	size_t id_count = ARRAY_SIZE(ids);
	bt_id_get(ids, &id_count);
	if (id_count > 0) {
		bt_addr_le_to_str(&ids[0], g_boot.address, sizeof(g_boot.address));
	}
#endif
	char crash[44] = "none";
	if (g_boot.fault_valid) {
		snprintk(crash, sizeof(crash), "pc 0x%08x lr 0x%08x kind %u", g_boot.fault_pc, g_boot.fault_lr,
			 g_boot.fault_reason);
	}
	LOG_INF("boot summary: fw %s, reset %s, prev uptime %u s, short resets %u, crash %s, store flags "
		"0x%02x, level %u, battery %u mV usb %d charging %d, ble %s, up %u s",
		XBIKE_FW_VERSION, reset_name(g_boot.reason), g_boot.previous_uptime_s, g_boot.short_resets,
		crash, g_boot.store_flags, g_boot.restored_level, g_boot.power.battery_mv,
		g_boot.power.usb_present, g_boot.power.charging, g_boot.address,
		static_cast<unsigned>(k_uptime_get() / 1000));
#if defined(CONFIG_XBIKE_DEBUG_BUILD)
	// Line 2: what the bench checklist reads instead of the one-shot start-up lines that the USB
	// host loses (docs/bench-checklist.md). Debug-class builds only: nothing of it is in release.
	const DisplayStats d = display_stats();
	const BleFacts b = ble_facts();
	// The controller's TX power is read per connection (the advertising power is not readable
	// in this controller build, ble_cycling_zephyr.cpp), so it is unknown until the first link.
	char tx[32] = "not read (no connection yet)";
	if (b.controller_tx_read) {
		snprintk(tx, sizeof(tx), "%d dBm (link)", b.controller_tx_dbm);
	}
	LOG_INF("boot summary: display %s, errors %u, retries %u, frames %u; serial %s; tx power "
		"controller %s, advertised %d dBm",
		display_state(d), d.errors, d.start_retries, d.frames_written, b.serial, tx,
		b.advertised_tx_dbm);
#endif
	if (IS_ENABLED(CONFIG_XBIKE_DEBUG_BUILD)) {
		k_work_reschedule(k_work_delayable_from_work(work), K_SECONDS(60));
	}
}
K_WORK_DELAYABLE_DEFINE(g_summary_work, log_boot_summary);

// The tail of the Bluetooth address the BLE adapter will create (ble/ble_address.h), for the
// information screen; known before the radio starts. 0 when the chip gives no device ID.
std::uint16_t address_tail()
{
	std::uint8_t id[16];
	const ssize_t len = hwinfo_get_device_id(id, sizeof(id));
	if (len <= 0) {
		return 0;
	}
	return ble::address_tail(ble::static_address_from_device_id(id, static_cast<std::size_t>(len)));
}

} // namespace

int main(void)
{
	// ---- 1. HOOK (FW2.5): P0.14 output LOW. Nothing may run before this line. -------------
	Power &power = power_adapter();
	power.init_early();
	perf::init();  // bench counters (debug/bench only; empty in release)

	// ---- 2. HOOK (FW2.8): reset reason and retained uptime of the previous boot. ----------
	Watchdog &watchdog = watchdog_adapter();
	const ResetInfo reset = watchdog.reset_info();
	g_boot.reason = reset.reason;
	g_boot.previous_uptime_s = reset.previous_uptime_s;
	g_boot.short_resets = watchdog.consecutive_short_resets();
	g_boot.fault_valid = reset.fault_valid;
	g_boot.fault_pc = reset.fault_pc;
	g_boot.fault_lr = reset.fault_lr;
	g_boot.fault_reason = reset.fault_reason;
	LOG_INF("boot: reset %s, previous uptime %u s", reset_name(reset.reason), reset.previous_uptime_s);

	// ---- 3. HOOK (FW2.5): battery measured BEFORE any radio starts (5.6). -----------------
	const BootPower boot_power = power.measure_boot();
	g_boot.power = boot_power;

	// ---- 4. Persisted state (FW2.7). Defaults on any error (S4). --------------------------
	Store &store = store_adapter();
	const StoredState stored = store.load();
	g_boot.store_flags = stored.flags;
	g_boot.restored_level = stored.level;
	if (stored.flags != 0) {  // S4: defaults were used; the core journals it
		LOG_WRN("store: load flags 0x%02x (defaults used; journaled as SettingsProblem)", stored.flags);
	}

	// ---- 5. Boot event, handled on this thread: the app thread does not exist yet. --------
	Leds &led = led_adapter();
	led.init();
#if defined(CONFIG_XBIKE_GRIP_DEMO)
	// The demo variant (demo.conf): a short cooldown, so the fake holds of grip_gpio.cpp show the celebration again.
	AppConfig app_config{};
	app_config.grip.cooldown_ticks = 5U * kTicksPerSecond;
	static AppCore core(app_config);
#else
	static AppCore core;
#endif
	Adapters adapters;
	adapters.ble = &ble_cycling_adapter();
	adapters.store = &store;
	adapters.led = &led;
	adapters.power = &power;
	adapters.watchdog = &watchdog;
	adapters.display = &display_adapter();
	adapters.grip = &grip_adapter();
	adapters.enter_bootloader = enter_uf2_bootloader;
	adapters.display->init();  // the panel starts asleep; the core switches it on
#if defined(CONFIG_XBIKE_MATTER)
	adapters.home = &home_adapter();
#endif
	static AppThread app(core, event_queue(), adapters);
	app.init();
	// ---- Diagnostics providers (FW2.7): reset reason, counters and the journal, as snapshots. ----
	diag_snapshot_install(static_cast<std::uint8_t>(reset.reason));
	app.set_post_handler(diag_snapshot_publish);
	ButtonInput &buttons = buttons_adapter();
	BootInfo info;
	info.buttons = buttons.initial_state();  // U15, U16: a held button stays silent
	info.fw_version = XBIKE_FW_VERSION;
	info.address_tail = address_tail();
	app.handle(Event::of(now_ticks(), make_boot(reset, boot_power, stored, info)));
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
	adapters.grip->init(event_queue());  // the board stays off until a ride (GripPower)
	buttons.init(event_queue());
	adapters.ble->init(event_queue());
#if defined(CONFIG_XBIKE_MATTER)
	adapters.home->init(event_queue());  // Matter itself starts on the StartMatter command
#endif

	// ---- 7. The app thread. main() returns; its thread ends. -----------------------------
	app.start();
	bt_addr_le_t ids[CONFIG_BT_ID_MAX];
	size_t id_count = ARRAY_SIZE(ids);
	bt_id_get(ids, &id_count);
	if (id_count > 0) {
		bt_addr_le_to_str(&ids[0], g_boot.address, sizeof(g_boot.address));
	}
	LOG_INF("xbike: running, %s, reset %s, previous uptime %u s",
		IS_ENABLED(CONFIG_XBIKE_MATTER) ? "full" : "ble_only", reset_name(reset.reason),
		reset.previous_uptime_s);
	if (IS_ENABLED(CONFIG_XBIKE_DEBUG_BUILD)) {
		k_work_schedule(&g_summary_work, K_SECONDS(5));
	}
	return 0;
}
