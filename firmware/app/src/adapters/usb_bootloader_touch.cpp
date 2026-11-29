// Bootloader entry over USB for debug-class builds (debug and bench; CONFIG_XBIKE_USB_BOOTLOADER_TOUCH).
//
// The Arduino "1200 bps touch": the host sets the CDC ACM port (the console port) to 1200 baud and
// then drops DTR. This file notices it, writes 0x57 to POWER.GPREGRET and resets; the Adafruit
// bootloader then comes up as the UF2 drive, so nobody has to hit the double press of RESET.
//
// How it is detected: this SDK's USB device stack "next" CDC ACM driver
// (zephyr/subsys/usb/device_next/class/usbd_cdc_acm.c) has NO callback for line-coding or
// control-line changes; it only exposes the state through uart_line_ctrl_get()
// (UART_LINE_CTRL_BAUD_RATE, UART_LINE_CTRL_DTR; needs CONFIG_UART_LINE_CTRL, selected by the
// Kconfig symbol). So a delayable work item on the system work queue polls both every 100 ms and
// feeds usb/touch_logic.h (host-tested). The cost is one tiny work item, in builds that already
// run the USB stack.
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
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

#include <hal/nrf_power.h>
#include <hal/nrf_wdt.h>

#include "ble_cycling.h"
#include "usb/touch_logic.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace {

constexpr std::uint32_t kDfuMagicUf2Reset = 0x57;  // Adafruit bootloader src/main.c:112
constexpr std::uint32_t kGpregret0 = 0;            // GPREGRET, not GPREGRET2 (main.c:166-182)
constexpr int kPollMs = 100;

const device *const g_cdc = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
xbike::app::usb::TouchDetector g_detector;

void enter_bootloader()
{
	LOG_INF("usb: 1200 baud touch, restarting into the UF2 bootloader");

	// Bluetooth: stop advertising and drop the links so the peers see a clean disconnect, not a
	// supervision timeout. (Those commands are meant for the app thread; they only take the
	// adapter's own spinlock and call thread-safe host functions, and the reset follows at once.)
	xbike::app::BleCycling &ble = xbike::app::ble_cycling_adapter();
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

void poll(k_work *work);
K_WORK_DELAYABLE_DEFINE(g_poll_work, poll);

void poll(k_work *work)
{
	uint32_t baud = 0;
	uint32_t dtr = 0;
	if (uart_line_ctrl_get(g_cdc, UART_LINE_CTRL_BAUD_RATE, &baud) == 0 &&
	    uart_line_ctrl_get(g_cdc, UART_LINE_CTRL_DTR, &dtr) == 0) {
		if (g_detector.step(baud, dtr != 0)) {
			enter_bootloader();  // does not return
		}
	}
	k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(kPollMs));
}

int usb_touch_init()
{
	if (!device_is_ready(g_cdc)) {
		LOG_WRN("usb: console CDC ACM not ready, 1200 baud touch disabled");
		return 0;
	}
	k_work_schedule(&g_poll_work, K_MSEC(kPollMs));
	return 0;
}

} // namespace

SYS_INIT(usb_touch_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
