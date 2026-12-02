// The `power` adapter (FW2.5, docs/firmware-architecture.md 3.2, 5.6): P0.14, battery SAADC on
// AIN7, charge status (P0.17), USB presence, System OFF. It measures and posts; the core filters
// and decides (battery.h: median of 5, thresholds, hysteresis).
//
// Everything board-specific comes from the devicetree (boards/xiao_ble.overlay, "power adapter"
// block) or from power_hw.h, so the native_sim tests (tests/power) run this file unchanged with
// adc_emul and gpio_emul.
//
// Measurement: one SAADC conversion = 2^4 oversampled samples (about 0.7 ms) -> microvolts at the
// pin -> times full-ohms / output-ohms (1510k / 510k = 2.961) -> millivolts at the battery.
//   measure_boot():   XBIKE_BATTERY_BOOT_SAMPLES conversions 1 ms apart, median (radio still off).
//   sample_battery(): XBIKE_BATTERY_BURST_SAMPLES conversions XBIKE_BATTERY_BURST_SPACING_MS apart
//                     on the system work queue, median, one BatterySample posted.
// DECISION: "measured only when the radio is silent" (5.6). NCS offers no simple Zephyr-level
//   "radio idle" hook (MPSL radio notifications / timeslots would tie this adapter to the
//   controller). Instead the burst is spread over ~12 ms so one radio event (a few ms of TX/RX
//   current) can spoil at most one or two of the 5 conversions, the burst median drops them, and
//   the core takes another median over 5 bursts. A sag that lasts longer than the burst is a real
//   load, not a measurement error.
#include "power.h"

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/adc/voltage_divider.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <xbike/app_events.h>

#include "../event_queue.h"
#include "battery_test_ramp.h"
#include "power_hw.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

#define XBIKE_P014_HOG DT_NODELABEL(xbike_p014_hog)
#define XBIKE_VBATT DT_NODELABEL(xbike_vbatt)

static_assert(DT_NODE_EXISTS(XBIKE_P014_HOG), "the P0.14 gpio-hog is missing from the devicetree");
static_assert(DT_PROP(XBIKE_P014_HOG, output_low), "the P0.14 hog must be output-low");
static_assert((DT_GPIO_HOG_FLAGS_BY_IDX(XBIKE_P014_HOG, 0) & GPIO_ACTIVE_LOW) == 0,
	      "the P0.14 hog must be active-high: output-low then means physically LOW");
static_assert(!DT_NODE_HAS_PROP(XBIKE_VBATT, power_gpios),
	      "no power-gpios on the divider: a driver would drive P0.14 HIGH (E1)");

namespace xbike::app {

namespace {

constexpr std::size_t kBootSamples = CONFIG_XBIKE_BATTERY_BOOT_SAMPLES;
constexpr std::size_t kBurstSamples = CONFIG_XBIKE_BATTERY_BURST_SAMPLES;
constexpr std::size_t kMaxSamples = kBootSamples > kBurstSamples ? kBootSamples : kBurstSamples;

const voltage_divider_dt_spec g_divider = VOLTAGE_DIVIDER_DT_SPEC_GET(XBIKE_VBATT);
const gpio_dt_spec g_charge = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), xbike_charge_gpios);
const device *const g_p014_port = DEVICE_DT_GET(DT_PARENT(XBIKE_P014_HOG));
constexpr gpio_pin_t kP014Pin = DT_GPIO_HOG_PIN_BY_IDX(XBIKE_P014_HOG, 0);

// Test only (batdemo, CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN > 0): lowers the reading handed to
// the core by ramp * minutes since boot. With the default 0 it returns the reading unchanged.
std::uint16_t test_ramped(std::uint16_t raw)
{
	if constexpr (CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN > 0) {
		const std::uint16_t out = ramped_battery_mv(
			raw, CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN,
			static_cast<std::uint64_t>(k_uptime_get()));
		LOG_INF("battery test: raw %u mV, reported %u mV", raw, out);
		return out;
	} else {
		return raw;
	}
}

std::uint16_t median(std::uint16_t *v, std::size_t n)
{
	std::sort(v, v + n);
	return v[n / 2];
}

class NrfPower final : public Power {
 public:
	void init_early() override;
	BootPower measure_boot() override;
	int init(EventQueue &events) override;
	void sample_battery() override;
	void enter_low_battery() override;

 private:
	static void burst_step(k_work *);
	int adc_setup();
	// One conversion in millivolts at the battery; 0 on any error (the core ignores 0 mV).
	std::uint16_t read_mv();
	bool charging() const { return gpio_pin_get_dt(&g_charge) > 0; }

	EventQueue *events_ = nullptr;
	bool adc_ready_ = false;
	bool calibrated_ = false;
	atomic_t busy_ = ATOMIC_INIT(0);
	std::size_t burst_count_ = 0;
	std::uint16_t burst_[kMaxSamples] = {};
	k_work_delayable work_ = {};
};

NrfPower g_power;

void NrfPower::init_early()
{
	// P0.14: already LOW since the EARLY init (board) and the gpio-hog (POST_KERNEL). Configure it
	// once more the same way: gpio drivers write OUT=0 before DIR=output, so this cannot glitch.
	const int rc = gpio_pin_configure(g_p014_port, kP014Pin, GPIO_OUTPUT_LOW);
	if (rc != 0) {
		LOG_ERR("P0.14 output-low failed (%d)", rc);
	}

	const int fl = power_hw::flash_deep_power_down();
	if (fl != 0 && fl != -ENOTSUP) {
		LOG_ERR("QSPI flash deep power-down failed (%d)", fl);
	}

	// Charge status input with pull-up, configured once (5.6; see the overlay for why the pull-up).
	if (gpio_is_ready_dt(&g_charge)) {
		(void)gpio_pin_configure_dt(&g_charge, GPIO_INPUT);
	}
	(void)adc_setup();
	k_work_init_delayable(&work_, burst_step);
}

int NrfPower::adc_setup()
{
	if (adc_ready_) {
		return 0;
	}
	if (!adc_is_ready_dt(&g_divider.port)) {
		LOG_ERR("battery ADC not ready");
		return -ENODEV;
	}
	const int rc = adc_channel_setup_dt(&g_divider.port);
	if (rc != 0) {
		LOG_ERR("battery ADC channel setup failed (%d)", rc);
		return rc;
	}
	adc_ready_ = true;
	return 0;
}

std::uint16_t NrfPower::read_mv()
{
	if (adc_setup() != 0) {
		return 0;
	}
	std::int16_t raw = 0;
	adc_sequence seq = {};
	seq.buffer = &raw;
	seq.buffer_size = sizeof(raw);
	if (adc_sequence_init_dt(&g_divider.port, &seq) != 0) {
		return 0;
	}
	seq.calibrate = !calibrated_;  // SAADC offset calibration once, on the first conversion
	if (adc_read_dt(&g_divider.port, &seq) != 0) {
		return 0;
	}
	calibrated_ = true;
	std::int32_t uv = raw < 0 ? 0 : raw;  // single-ended: small negative = 0 V
	if (adc_raw_to_microvolts_dt(&g_divider.port, &uv) != 0) {
		return 0;
	}
	std::int64_t battery_uv = uv;
	if (voltage_divider_scale64_dt(&g_divider, &battery_uv) != 0) {
		return 0;
	}
	const std::int64_t mv = (battery_uv + 500) / 1000;
	return static_cast<std::uint16_t>(std::clamp<std::int64_t>(mv, 0, UINT16_MAX));
}

BootPower NrfPower::measure_boot()
{
	std::uint16_t v[kBootSamples] = {};
	for (std::size_t i = 0; i < kBootSamples; ++i) {
		if (i != 0) {
			k_sleep(K_MSEC(1));
		}
		v[i] = read_mv();
	}
	BootPower p;
	p.battery_mv = test_ramped(median(v, kBootSamples));
	p.usb_present = power_hw::vbus_present();
	p.charging = charging();
	LOG_INF("boot battery %u mV, usb %d, charging %d", p.battery_mv, p.usb_present, p.charging);
	return p;
}

int NrfPower::init(EventQueue &events)
{
	events_ = &events;
	return adc_setup();
}

void NrfPower::sample_battery()
{
	if (!atomic_cas(&busy_, 0, 1)) {
		return;  // a burst is running; its BatterySample answers this request too
	}
	burst_count_ = 0;
	(void)k_work_schedule(&work_, K_NO_WAIT);
}

void NrfPower::burst_step(k_work *)
{
	NrfPower &self = g_power;  // the only instance (offsetof on a polymorphic class is not portable)
	self.burst_[self.burst_count_++] = self.read_mv();
	if (self.burst_count_ < kBurstSamples) {
		(void)k_work_schedule(&self.work_, K_MSEC(CONFIG_XBIKE_BATTERY_BURST_SPACING_MS));
		return;
	}
	BatterySample s{};
	s.millivolts = test_ramped(median(self.burst_, kBurstSamples));
	s.usb_present = power_hw::vbus_present();
	s.charging = self.charging();
	atomic_set(&self.busy_, 0);
	if (self.events_ != nullptr) {
		(void)self.events_->post(Event::of(now_ticks(), s));
	}
}

void NrfPower::enter_low_battery()
{
	LOG_WRN("low battery: System OFF (wake: RESET or USB)");
	k_work_cancel_delayable(&work_);
	power_hw::system_off();
}

} // namespace

Power &power_adapter()
{
	return g_power;
}

} // namespace xbike::app
