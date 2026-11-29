// L2: the power and led adapters on native_sim (FW2.5, docs/firmware-architecture.md 5.6, E1-E3).
//
// The real power_nrf.cpp and led_gpio.cpp run against adc_emul and gpio_emul with the board's node
// labels (app.overlay). A battery voltage is emulated at the divider OUTPUT (AIN7 = VBAT * 510k /
// 1510k). P0.14 is watched for the whole run: gpio_emul fires a gpio_callback on every configure
// and every output write of the pin, and the ADC input function checks the pin before every
// conversion.
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc/adc_emul.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

#include <cstdint>
#include <cstdlib>

#include <xbike/app_events.h>

#include "adapters/led.h"
#include "adapters/power.h"
#include "adapters/power_hw.h"
#include "event_queue.h"

LOG_MODULE_REGISTER(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app::power_hw {
extern bool g_fake_vbus;
extern int g_fake_flash_dpd_calls;
} // namespace xbike::app::power_hw

using namespace xbike;
using namespace xbike::app;

namespace {

const device *const g_gpio = DEVICE_DT_GET(DT_NODELABEL(gpio0));
const device *const g_adc = DEVICE_DT_GET(DT_NODELABEL(xbike_adc));
constexpr gpio_pin_t kP014 = 14;
constexpr gpio_pin_t kCharge = 17;
constexpr gpio_pin_t kRed = 26;
constexpr gpio_pin_t kGreen = 30;
constexpr gpio_pin_t kBlue = 6;
constexpr unsigned kAin7 = 7;
constexpr int kToleranceMv = 20;

// ---- P0.14 monitor ---------------------------------------------------------------------------

atomic_t g_p014_events;      // configure/write callbacks seen for P0.14
atomic_t g_p014_violations;  // any of them leaving the pin not output-LOW
atomic_t g_adc_reads;
atomic_t g_adc_reads_bad;    // conversions started while P0.14 was not output-LOW
gpio_callback g_p014_cb;

bool p014_is_output_low()
{
	gpio_flags_t flags = 0;
	if (gpio_emul_flags_get(g_gpio, kP014, &flags) != 0) {
		return false;
	}
	const bool output = (flags & GPIO_OUTPUT) != 0;
	const bool input = (flags & GPIO_INPUT) != 0;
	return output && !input && gpio_emul_output_get(g_gpio, kP014) == 0;
}

void p014_changed(const device *, gpio_callback *, gpio_port_pins_t pins)
{
	if ((pins & BIT(kP014)) == 0) {
		return;
	}
	atomic_inc(&g_p014_events);
	if (!p014_is_output_low()) {
		atomic_inc(&g_p014_violations);
	}
}

void assert_p014_never_left_output_low()
{
	zassert_true(p014_is_output_low(), "P0.14 is not output LOW now");
	zassert_equal(atomic_get(&g_p014_violations), 0,
		      "P0.14 was set HIGH, to input or disconnected %ld times",
		      atomic_get(&g_p014_violations));
	zassert_equal(atomic_get(&g_adc_reads_bad), 0, "an ADC conversion ran with P0.14 not LOW");
}

// ---- emulated battery ------------------------------------------------------------------------

std::uint32_t g_battery_mv = 3700;

int ain7_input(const device *, unsigned int, void *, std::uint32_t *result)
{
	atomic_inc(&g_adc_reads);
	if (!p014_is_output_low()) {
		atomic_inc(&g_adc_reads_bad);
	}
	// Divider output in mV, rounded: the voltage the SAADC would see at AIN7.
	*result = (g_battery_mv * 510U + 1510U / 2U) / 1510U;
	return 0;
}

void set_battery(std::uint32_t mv)
{
	g_battery_mv = mv;
}

void set_charge_pin(int level)
{
	zassert_ok(gpio_emul_input_set(g_gpio, kCharge, level));
}

int led_level(gpio_pin_t pin)
{
	return gpio_emul_output_get(g_gpio, pin);  // physical: LEDs are active low, 1 = off
}

XBIKE_EVENT_MSGQ_DEFINE(g_test_msgq, 8);
EventQueue g_events(&g_test_msgq);
bool g_power_ready = false;

BatterySample take_sample()
{
	Event e{};
	zassert_true(g_events.take(e, K_SECONDS(1)), "no BatterySample within 1 s");
	zassert_equal(e.type, EventType::BatterySample, "wrong event %d", static_cast<int>(e.type));
	return e.battery;
}

void *power_setup()
{
	// Before main-equivalent code runs: the gpio-hog (POST_KERNEL) must already hold P0.14 LOW,
	// and no conversion has happened yet.
	zassert_true(p014_is_output_low(), "P0.14 not output LOW after the gpio-hog");
	zassert_equal(atomic_get(&g_adc_reads), 0);

	gpio_init_callback(&g_p014_cb, p014_changed, BIT(kP014));
	zassert_ok(gpio_add_callback(g_gpio, &g_p014_cb));
	zassert_ok(adc_emul_value_func_set(g_adc, kAin7, ain7_input, nullptr));

	Power &power = power_adapter();
	power.init_early();
	zassert_true(p014_is_output_low(), "P0.14 not output LOW after init_early()");
	zassert_true(atomic_get(&g_p014_events) >= 1, "the monitor did not see init_early's configure");
	zassert_equal(power_hw::g_fake_flash_dpd_calls, 1, "init_early must power the flash down");
	zassert_ok(led_adapter().init());
	return nullptr;
}

void power_before(void *)
{
	power_hw::g_fake_vbus = false;
	set_charge_pin(1);  // /CHG open: not charging
	set_battery(3700);
	k_msgq_purge(&g_test_msgq);
}

} // namespace

ZTEST_SUITE(power, nullptr, power_setup, power_before, nullptr, nullptr);

ZTEST(power, test_measure_boot_millivolts)
{
	for (const std::uint32_t mv : {3200U, 3700U, 4200U}) {
		set_battery(mv);
		const BootPower p = power_adapter().measure_boot();
		zassert_within(p.battery_mv, mv, kToleranceMv, "boot: %u mV for %u mV", p.battery_mv,
			       mv);
		zassert_false(p.charging);
		zassert_false(p.usb_present);
	}
	zassert_true(atomic_get(&g_adc_reads) >= 3 * CONFIG_XBIKE_BATTERY_BOOT_SAMPLES);
	assert_p014_never_left_output_low();
}

ZTEST(power, test_measure_boot_charging_and_usb)
{
	set_charge_pin(0);  // /CHG low = charging
	power_hw::g_fake_vbus = true;
	BootPower p = power_adapter().measure_boot();
	zassert_true(p.charging);
	zassert_true(p.usb_present);

	set_charge_pin(1);
	power_hw::g_fake_vbus = false;
	p = power_adapter().measure_boot();
	zassert_false(p.charging);
	zassert_false(p.usb_present);
	assert_p014_never_left_output_low();
}

ZTEST(power, test_sample_battery_posts_one_sample)
{
	Power &power = power_adapter();
	if (!g_power_ready) {
		zassert_ok(power.init(g_events));
		g_power_ready = true;
	}
	for (const std::uint32_t mv : {3200U, 3700U, 4200U}) {
		set_battery(mv);
		const long reads = atomic_get(&g_adc_reads);
		const std::uint64_t t0 = now_ticks();
		power.sample_battery();
		power.sample_battery();  // a second request during the burst gets the same answer
		const BatterySample s = take_sample();
		zassert_within(s.millivolts, mv, kToleranceMv, "sample: %u mV for %u mV", s.millivolts,
			       mv);
		zassert_equal(atomic_get(&g_adc_reads) - reads, CONFIG_XBIKE_BATTERY_BURST_SAMPLES);
		// The burst is spread out (radio events), not back to back.
		const std::uint64_t spread_ms = (now_ticks() - t0) * 1000U / 32768U;
		zassert_true(spread_ms + 1 >= (CONFIG_XBIKE_BATTERY_BURST_SAMPLES - 1) *
						      CONFIG_XBIKE_BATTERY_BURST_SPACING_MS,
			     "burst took %u ms", static_cast<unsigned>(spread_ms));
		zassert_equal(k_msgq_num_used_get(&g_test_msgq), 0, "more than one sample posted");
	}
	assert_p014_never_left_output_low();
}

ZTEST(power, test_sample_battery_charging_flag)
{
	Power &power = power_adapter();
	if (!g_power_ready) {
		zassert_ok(power.init(g_events));
		g_power_ready = true;
	}
	set_battery(4200);
	set_charge_pin(0);
	power_hw::g_fake_vbus = true;
	power.sample_battery();
	BatterySample s = take_sample();
	zassert_true(s.charging);
	zassert_true(s.usb_present);

	set_charge_pin(1);
	power.sample_battery();
	s = take_sample();
	zassert_false(s.charging);
	zassert_true(s.usb_present);
	assert_p014_never_left_output_low();
}

ZTEST(power, test_led_patterns_end_dark)
{
	Leds &led = led_adapter();
	zassert_equal(led_level(kRed), 1);
	zassert_equal(led_level(kGreen), 1);
	zassert_equal(led_level(kBlue), 1);

	led.set(LedPattern::BootFlash);
	zassert_equal(led_level(kGreen), 0, "green on during the boot flash");
	k_sleep(K_MSEC(300));
	zassert_equal(led_level(kGreen), 1, "boot flash must end by itself");

	led.set(LedPattern::BatteryWarning);
	zassert_equal(led_level(kRed), 0);
	k_sleep(K_MSEC(150));
	zassert_equal(led_level(kRed), 1, "off between blinks");
	k_sleep(K_MSEC(200));
	zassert_equal(led_level(kRed), 0, "second blink");
	led.set(LedPattern::Off);
	zassert_equal(led_level(kRed), 1, "Off stops the pattern at once");
	k_sleep(K_MSEC(1000));
	zassert_equal(led_level(kRed), 1);
	zassert_equal(led_level(kGreen), 1);
	zassert_equal(led_level(kBlue), 1);
	assert_p014_never_left_output_low();
}

// FW3.15 review: System OFF must not leave the device's reed pull-up on (the GPIO configuration
// survives System OFF; 230 uA with the magnet resting on the reed). system_off() itself is nRF-only;
// the pin change it makes is power_hw::reed_pin_off(), run here: no pull, no input, no output, no
// interrupt afterwards.
ZTEST(power, test_reed_pin_off_leaves_no_pull_up)
{
	const gpio_dt_spec reed = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_reed), gpios);
	zassert_ok(gpio_pin_configure_dt(&reed, GPIO_INPUT | GPIO_PULL_UP));
	zassert_ok(gpio_pin_interrupt_configure_dt(&reed, GPIO_INT_EDGE_BOTH));
	power_hw::reed_pin_off();
	gpio_flags_t f = 0;
	zassert_ok(gpio_emul_flags_get(reed.port, reed.pin, &f));
	zassert_equal(f & (GPIO_PULL_UP | GPIO_PULL_DOWN), 0u, "pull left on: 0x%x", f);
	zassert_equal(f & (GPIO_INPUT | GPIO_OUTPUT), 0u, "pin not disconnected: 0x%x", f);
	zassert_equal(f & GPIO_INT_ENABLE, 0u, "interrupt left on: 0x%x", f);
	assert_p014_never_left_output_low();
}

// Runs last (names are sorted): the whole run's verdict on P0.14.
ZTEST(power, test_zz_p014_output_low_for_the_whole_run)
{
	zassert_true(atomic_get(&g_adc_reads) > 0, "no conversions ran");
	assert_p014_never_left_output_low();
}
