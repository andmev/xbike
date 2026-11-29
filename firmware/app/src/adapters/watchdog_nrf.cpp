// The `watchdog` adapter on the nRF52840 (FW2.8, docs/firmware-architecture.md 3.3, 5.7): the
// hardware watchdog wdt0, the reset cause, the previous uptime and the fault fingerprint in
// retained RAM, the fatal-error handler. The logic is in watchdog/watchdog_core.cpp and
// watchdog/reset_logic.h (tested on the host and on native_sim); this file only wires it to the
// chip.
//
// Hardware facts this relies on. Sources: nRF52840 Product Specification, chapter WDT
// (docs.nordicsemi.com/bundle/ps_nrf52840/page/wdt.html); NCS 3.4.2 modules/hal/nordic/nrfx
// (nrf_wdt.h, nrfx_wdt.c) and zephyr/drivers/watchdog/wdt_nrfx.c; Adafruit nRF52 bootloader
// src/main.c (github.com/adafruit/Adafruit_nRF52_Bootloader); Nordic DevZone 85191 for the soft
// reset behaviour (not verified on a board):
//  - nRF52840 has no WDT STOP task (NRF_WDT_HAS_STOP is 0 in nrfx); once started the watchdog
//    runs until a reset, and CONFIG/CRV/RREN are locked. wdt_nrfx.c: disable() returns -EPERM.
//  - The WDT keeps running through a soft reset (SREQ) and a CPU lockup; a watchdog reset, a pin
//    reset, power-on and a wake from System OFF reset it. After our own fatal-error reboot the
//    counter therefore keeps counting through the bootloader and the start of this firmware, so
//    reset_info() reloads it at once if it is running.
//  - CONFIG.SLEEP is left at its default (run while the CPU sleeps); only CONFIG.HALT is paused
//    (WDT_OPT_PAUSE_HALTED_BY_DBG), so a debugger halt does not trigger a reset.
//  - The Adafruit bootloader's main.c never touches the WDT (its lib/sdk11/.../bootloader_dfu/
//    bootloader.c wait_for_events() DOES reload it while it sits in DFU mode, 0.6.1), and it does
//    not clear RESETREAS (the application must, which reset_info() does). Entering UF2 mode after a double RESET is a pin
//    reset, which resets the WDT, so a slow UF2 copy is not cut short by it. The bootloader keeps
//    its double-reset marker in RAM at 0x20007F7C and writes it on every pin reset. The retained record therefore lives in its own region at the
//    top of RAM (boards/xiao_ble.overlay, "watchdog adapter" block), far from it.
#include "watchdog.h"

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

#include <hal/nrf_wdt.h>

#include "watchdog/watchdog_core.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

using namespace xbike::app::wdt;

// The cause constants in reset_logic.h mirror Zephyr's hwinfo flags.
static_assert(kCausePin == RESET_PIN && kCauseSoftware == RESET_SOFTWARE &&
		      kCauseBrownout == RESET_BROWNOUT && kCausePor == RESET_POR &&
		      kCauseWatchdog == RESET_WATCHDOG && kCauseDebug == RESET_DEBUG &&
		      kCauseLowPowerWake == RESET_LOW_POWER_WAKE &&
		      kCauseCpuLockup == RESET_CPU_LOCKUP,
	      "reset_logic.h kCause* must equal the hwinfo RESET_* flags");
static_assert(sizeof(Retained) % 4 == 0, "retained record is word sized");

#define XBIKE_WDT DT_NODELABEL(wdt0)
#define XBIKE_RETAINED_NODE DT_NODELABEL(xbike_retained)
static_assert(DT_NODE_HAS_STATUS(XBIKE_WDT, okay), "wdt0 must be enabled");
static_assert(DT_REG_SIZE(XBIKE_RETAINED_NODE) >= sizeof(Retained),
	      "xbike_retained region is smaller than the retained record");

namespace {

// In the DT memory region "XBIKE_RETAINED" (NOLOAD: neither zeroed nor initialised by the
// startup code, so it keeps its contents across every reset that does not remove power).
__attribute__((section("XBIKE_RETAINED"), aligned(4))) Retained g_retained;

const device *const g_wdt = DEVICE_DT_GET(XBIKE_WDT);
int g_channel = -1;

int hw_install(std::uint32_t timeout_ms)
{
	if (!device_is_ready(g_wdt)) {
		return -ENODEV;
	}
	wdt_timeout_cfg cfg = {};
	cfg.flags = WDT_FLAG_RESET_SOC;
	cfg.window.min = 0;
	cfg.window.max = timeout_ms;
	cfg.callback = nullptr;
	const int ch = wdt_install_timeout(g_wdt, &cfg);
	if (ch < 0) {
		return ch;
	}
	g_channel = ch;
	return 0;
}

// Run while the CPU sleeps (the default); pause only while a debugger halts the CPU.
int hw_setup()
{
	return wdt_setup(g_wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);
}

void hw_feed()
{
	(void)wdt_feed(g_wdt, g_channel);
}

bool hw_running()
{
	return nrf_wdt_started_check(NRF_WDT);
}

// Channel 0 is the only one this firmware ever enables, and RREN is kept by the peripheral.
void hw_feed_running()
{
	nrf_wdt_reload_request_set(NRF_WDT, NRF_WDT_RR0);
}

std::uint32_t hw_reset_cause()
{
	std::uint32_t cause = 0;
	if (hwinfo_get_reset_cause(&cause) != 0) {
		return 0;  // unreadable: treated as power-on, i.e. nothing is trusted
	}
	return cause;
}

void hw_clear_reset_cause()
{
	(void)hwinfo_clear_reset_cause();
}

void hw_reboot()
{
	sys_reboot(SYS_REBOOT_COLD);
}

std::uint32_t hw_uptime_s()
{
	return static_cast<std::uint32_t>(k_uptime_get() / 1000);
}

const WatchdogHal kHal = {
	hw_install,   hw_setup,           hw_feed,         hw_running,    hw_feed_running,
	hw_reset_cause, hw_clear_reset_cause, hw_reboot,   hw_uptime_s,   &g_retained,
};

WatchdogCore g_core(kHal);

} // namespace

namespace xbike::app {

Watchdog &watchdog_adapter()
{
	return g_core;
}

} // namespace xbike::app

// Fatal errors (fault, assert, stack overflow, kernel panic): store the fingerprint in retained
// RAM and reboot at once, no flash write (5.7, S3). Zephyr has already printed its dump when
// this is called; LOG_PANIC() flushes it first, so the debug build keeps the verbose output.
extern "C" void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
	std::uint32_t pc = 0;
	std::uint32_t lr = 0;
#if defined(CONFIG_ARM)
	if (esf != nullptr) {
		pc = esf->basic.pc;
		lr = esf->basic.lr;
	}
#else
	ARG_UNUSED(esf);
#endif
	LOG_PANIC();
	g_core.on_fatal(reason, pc, lr);
	CODE_UNREACHABLE;
}
