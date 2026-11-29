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
// The restart itself (GPREGRET 0x57, watchdog, reset) is enter_uf2_bootloader() in bootloader.cpp,
// shared with the both-buttons gesture of release builds.
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "bootloader.h"
#include "usb/touch_logic.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace {

constexpr int kPollMs = 100;

const device *const g_cdc = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
xbike::app::usb::TouchDetector g_detector;

void poll(k_work *work);
K_WORK_DELAYABLE_DEFINE(g_poll_work, poll);

void poll(k_work *work)
{
	uint32_t baud = 0;
	uint32_t dtr = 0;
	if (uart_line_ctrl_get(g_cdc, UART_LINE_CTRL_BAUD_RATE, &baud) == 0 &&
	    uart_line_ctrl_get(g_cdc, UART_LINE_CTRL_DTR, &dtr) == 0) {
		if (g_detector.step(baud, dtr != 0)) {
			LOG_INF("usb: 1200 baud touch");
			xbike::app::enter_uf2_bootloader();  // does not return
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
