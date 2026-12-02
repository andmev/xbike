// nRF52840 half of the `power` adapter (FW2.5, docs/firmware-architecture.md 5.6). See power_hw.h.
//
// P0.14, from reset to runtime (E1):
//   1. Reset .. the UF2 bootloader .. our reset vector: the pin has its reset configuration (input,
//      input buffer disconnected, no pull) = floating. Nothing in software can act earlier.
//   2. xbike_p014_early_low(), SYS_INIT level EARLY (right after the C runtime is set up, before
//      any driver or the kernel): OUT cleared FIRST, then DIR = output. The pin goes from floating
//      straight to LOW; OUT is 0 after reset anyway, so there is no instant at which it drives HIGH.
//   3. GPIO driver init (PRE_KERNEL_1) does not touch pin configuration; the gpio-hog in the
//      overlay (POST_KERNEL, CONFIG_GPIO_HOGS) configures GPIO_OUTPUT_LOW again: gpio_nrfx clears
//      OUT before it writes DIR, so the re-configuration cannot glitch HIGH.
//   4. power.init_early() (first line of main) configures GPIO_OUTPUT_LOW once more and checks it.
//   5. Nothing else in the firmware names the pin (tools/fw/check_p014.py). System OFF keeps the
//      GPIO configuration, so the pin stays LOW while the device is off.
#include "power_hw.h"

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/devicetree/gpio.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/poweroff.h>

#include <hal/nrf_gpio.h>
#include <hal/nrf_power.h>

#include <cstdint>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

#define XBIKE_P014_HOG DT_NODELABEL(xbike_p014_hog)

namespace {

static_assert(DT_NODE_EXISTS(XBIKE_P014_HOG), "the P0.14 gpio-hog is missing from the overlay");
static_assert(DT_PROP(XBIKE_P014_HOG, output_low), "the P0.14 hog must be output-low");
static_assert(DT_PROP(DT_PARENT(XBIKE_P014_HOG), port) == 0, "P0.14 hog must be on gpio0");
static_assert(DT_GPIO_HOG_PIN_BY_IDX(XBIKE_P014_HOG, 0) == 14, "P0.14 hog must be pin 14");
static_assert((DT_GPIO_HOG_FLAGS_BY_IDX(XBIKE_P014_HOG, 0) & GPIO_ACTIVE_LOW) == 0,
	      "the P0.14 hog must be active-high: output-low then means physically LOW");

constexpr std::uint32_t kP014 = NRF_GPIO_PIN_MAP(0, DT_GPIO_HOG_PIN_BY_IDX(XBIKE_P014_HOG, 0));

int xbike_p014_early_low()
{
	nrf_gpio_pin_clear(kP014);   // OUT = 0 first ...
	nrf_gpio_cfg_output(kP014);  // ... then DIR = output (input disconnected, no pull, no sense)
	return 0;
}

} // namespace

SYS_INIT(xbike_p014_early_low, EARLY, 0);

// Charge current (R6; Q14 decided: 100 mA, 2026-12-02; docs/findings.md): the BQ25101's ISET is 2.7 kOhm to GND
// plus 2.7 kOhm to P0.13. P0.13 left alone (input, disconnected: CONFIG_XBIKE_CHARGE_CURRENT_100MA=n)
// = about 50 mA; P0.13 driven LOW = 1.35 kOhm = about 100 mA (the default, y). Only that option
// drives it; System OFF keeps the GPIO configuration, so the choice also holds while the device is
// off and charging. Nothing else in the firmware names P0.13.
#if defined(CONFIG_XBIKE_CHARGE_CURRENT_100MA)
namespace {

static_assert(NRF_GPIO_PIN_MAP(0, 13) != kP014, "P0.13 is the charger's ISET, not the battery divider");

int xbike_charge_current_100ma()
{
	// Literal pin numbers: tools/fw/check_p014.py (C-RAW) proves them different from P0.14.
	nrf_gpio_pin_clear(NRF_GPIO_PIN_MAP(0, 13));
	nrf_gpio_cfg_output(NRF_GPIO_PIN_MAP(0, 13));
	return 0;
}

} // namespace

SYS_INIT(xbike_charge_current_100ma, EARLY, 1);
#endif

namespace xbike::app::power_hw {

int flash_deep_power_down()
{
#if DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(p25q16h)) && defined(CONFIG_PM_DEVICE)
	// nrf_qspi_nor: PM_DEVICE_ACTION_SUSPEND sends the DPD command (0xB9, because the node has
	// `has-dpd`), waits t-enter-dpd, uninitialises the QSPI peripheral and applies the "sleep"
	// pinctrl state (pins disconnected, CS pulled up so the chip stays deselected).
	const device *flash = DEVICE_DT_GET(DT_NODELABEL(p25q16h));
	if (!device_is_ready(flash)) {
		return -ENODEV;  // init failed (JEDEC ID): the chip's state is unknown
	}
	pm_device_state state;
	if (pm_device_state_get(flash, &state) == 0 && state == PM_DEVICE_STATE_SUSPENDED) {
		return 0;
	}
	const int rc = pm_device_action_run(flash, PM_DEVICE_ACTION_SUSPEND);
	return rc == -EALREADY ? 0 : rc;
#else
	return -ENOTSUP;
#endif
}

bool vbus_present()
{
	// POWER.USBREGSTATUS.VBUSDETECT: a register of the always-on POWER peripheral, valid with or
	// without the USB device stack.
	return nrf_power_usbregstatus_vbusdet_get(NRF_POWER);
}

void system_off()
{
	(void)irq_lock();  // no ISR or timer may turn an LED on or re-arm a GPIO sense after this

	// The GPIO configuration survives System OFF: an LED left on would drain the cell.
#define XBIKE_LED_OFF(alias)                                                                       \
	do {                                                                                        \
		const gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(alias), gpios);                  \
		(void)gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);                            \
	} while (0)
	XBIKE_LED_OFF(xbike_led_red);
	XBIKE_LED_OFF(xbike_led_green);
	XBIKE_LED_OFF(xbike_led_blue);
#undef XBIKE_LED_OFF
	const gpio_dt_spec charge = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), xbike_charge_gpios);
	(void)gpio_pin_configure_dt(&charge, GPIO_DISCONNECTED);
	// The reed pull-up (CONFIG_XBIKE_REED_PULLUP=y) would draw about 230 uA with the magnet on the
	// reed: no pull, input disconnected. Before the SENSE loop, so the loop's latch clear comes
	// after the last pin change.
	reed_pin_off();

	// Wake sources in System OFF on the nRF52840: RESET pin, GPIO DETECT (any pin with SENSE),
	// LPCOMP, NFC field sense, VBUS rising (RESETREAS.VBUS). We use none of LPCOMP/NFC, and clear
	// SENSE on every pin (the reed pin among them: it must not wake a flat battery). Only the
	// SENSE field is written (nrf_gpio_reconfigure keeps DIR/OUT), so P0.14 stays output LOW.
	for (std::uint32_t pin = 0; pin < 32U + 16U; ++pin) {
		if (nrf_gpio_pin_present_check(pin)) {
			nrf_gpio_cfg_sense_set(pin, NRF_GPIO_PIN_NOSENSE);
			// A DETECT already latched (LDETECT mode) would wake the chip at once.
			nrf_gpio_pin_latch_clear(pin);
		}
	}

	sys_poweroff();
}

} // namespace xbike::app::power_hw
