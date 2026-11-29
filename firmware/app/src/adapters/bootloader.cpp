// Restart into the UF2 bootloader (bootloader.h). Moved here from usb_bootloader_touch.cpp so that
// release builds, which have no USB stack, can run it for the both-buttons gesture.
//
// What the bootloader does with the value. Source: Adafruit_nRF52_Bootloader 0.6.1,
// src/main.c lines 99-113 (DFU_MAGIC_UF2_RESET 0x57 "with CDC and MSC interfaces",
// DFU_MAGIC_SERIAL_ONLY_RESET 0x4e, DFU_MAGIC_OTA_RESET 0xa8) and lines 166-182 (it reads
// NRF_POWER->GPREGRET, the first general purpose retention register, not GPREGRET2, starts DFU
// for 0x57 and clears the register). With 0x57 it waits only 3 s for USB to enumerate
// (main.c, bootloader_dfu_start(_ota_dfu, 3000, true)), then stays in UF2 mode.
//
// Watchdog. The nRF52840 watchdog cannot be stopped and survives a soft reset (SREQ, which is
// what sys_reboot(SYS_REBOOT_COLD) does on nRF: soc/nordic/common/reboot.c ends in
// NVIC_SystemReset(); nRF52840 Product Specification, chapter RESET, "Reset behavior": the
// watchdog is reset only by a watchdog, pin or power-on reset, never by SREQ; same fact as in
// watchdog_nrf.cpp; not verified on a board). A pin reset cannot be produced by software.
// The safe behaviour is in the BOOTLOADER, not here: Adafruit bootloader 0.6.1,
// lib/sdk11/components/libraries/bootloader_dfu/bootloader.c, wait_for_events() (lines ~110-123,
// "Feed all Watchdog just in case application enable it ... It even last through NVIC soft
// reset") reloads every watchdog channel in its main loop for as long as it stays in DFU mode.
// (watchdog_nrf.cpp says the bootloader never feeds it; main.c indeed never touches the WDT, the
// feeding is in bootloader.c.) So this firmware only reloads the watchdog once, right before the
// reset, so the short gap until the bootloader's first loop pass is covered by a full 60 s.
// DECISION: nothing more is done; no undocumented reset type is used.
#include "bootloader.h"

#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

#include <hal/nrf_power.h>
#include <hal/nrf_wdt.h>

#include "ble_cycling.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {
constexpr std::uint32_t kDfuMagicUf2Reset = 0x57;  // Adafruit bootloader src/main.c:112
constexpr std::uint32_t kGpregret0 = 0;            // GPREGRET, not GPREGRET2 (main.c:166-182)
} // namespace

void enter_uf2_bootloader()
{
	LOG_INF("restarting into the UF2 bootloader");

	// Bluetooth: stop advertising and drop the links so the peers see a clean disconnect, not a
	// supervision timeout. (The adapter takes its own spinlock and calls thread-safe host
	// functions, so this is safe from the app thread and from the USB poll work item.) The panel is
	// already blank: the app thread waited for the display before calling this (D14). The USB
	// touch path does not blank it.
	BleCycling &ble = ble_cycling_adapter();
	ble.adv_stop();
	ble.disconnect_all();
	k_msleep(150);  // let the disconnect reach the controller

	LOG_PANIC();  // flush the log backends

	// One full watchdog period for the bootloader to take over (it then feeds it itself).
	if (nrf_wdt_started_check(NRF_WDT)) {
		nrf_wdt_reload_request_set(NRF_WDT, NRF_WDT_RR0);
	}

	(void)irq_lock();
	nrf_power_gpregret_set(NRF_POWER, kGpregret0, kDfuMagicUf2Reset);
	sys_reboot(SYS_REBOOT_COLD);
}

} // namespace xbike::app
