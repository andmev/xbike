// The `led` adapter (FW2.5, docs/firmware-architecture.md 3.2, 5.6): the board's three LEDs
// (red P0.26, green P0.30, blue P0.06; anodes on 3V3, so active low) through the devicetree
// aliases xbike-led-red/-green/-blue (overlay "power adapter" block).
//
// The LEDs only show what the core commands (Led{pattern}); nothing here lights one on its own.
// A pattern is a short list of steps run by a one-shot k_timer (expiry in ISR context; GPIO set
// is ISR-safe). Idle = every LED pin driven HIGH (inactive): anode and cathode at 3V3, zero
// current, no timer running.
//
// DECISION: the pattern shapes are not fixed by the architecture; chosen short and cheap:
//   BootFlash       green 150 ms, once (the user sees the boot; the "5 slow RESETs" count it).
//   BatteryWarning  red 3 x 100 ms (200 ms apart), once, on entering WARNING. Not repeated: a
//                   periodic blink would cost current on an already low cell; the Watch shows
//                   the Battery Service level.
//   Off             everything off at once.
#include "led.h"

#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>

#include <cstddef>
#include <cstdint>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

constexpr std::uint8_t kRed = 1U << 0;
constexpr std::uint8_t kGreen = 1U << 1;
constexpr std::uint8_t kBlue = 1U << 2;

struct Step {
	std::uint8_t on;          // LEDs lit during this step
	std::uint16_t duration_ms;  // 0 = last step (its LEDs stay as set: always all off)
};

constexpr Step kBootFlash[] = {{kGreen, 150}, {0, 0}};
constexpr Step kBatteryWarning[] = {{kRed, 100}, {0, 200}, {kRed, 100}, {0, 200}, {kRed, 100},
				    {0, 0}};
constexpr Step kOff[] = {{0, 0}};

const gpio_dt_spec g_leds[] = {
	GPIO_DT_SPEC_GET(DT_ALIAS(xbike_led_red), gpios),
	GPIO_DT_SPEC_GET(DT_ALIAS(xbike_led_green), gpios),
	GPIO_DT_SPEC_GET(DT_ALIAS(xbike_led_blue), gpios),
};
static_assert(sizeof(g_leds) / sizeof(g_leds[0]) == 3, "red, green, blue");
static_assert(kBlue == 1U << 2, "bit i = g_leds[i]");

class GpioLeds final : public Leds {
 public:
	int init() override;
	void set(LedPattern pattern) override;

 private:
	static void expired(k_timer *);
	void apply(std::uint8_t mask);
	void run_step_locked();

	k_spinlock lock_ = {};
	k_timer timer_ = {};
	const Step *steps_ = kOff;
	std::size_t index_ = 0;
	bool ready_ = false;
};

GpioLeds g_led;

void GpioLeds::apply(std::uint8_t mask)
{
	for (std::size_t i = 0; i < sizeof(g_leds) / sizeof(g_leds[0]); ++i) {
		(void)gpio_pin_set_dt(&g_leds[i], (mask >> i) & 1U);
	}
}

void GpioLeds::run_step_locked()
{
	const Step &s = steps_[index_];
	apply(s.on);
	if (s.duration_ms != 0) {
		k_timer_start(&timer_, K_MSEC(s.duration_ms), K_NO_WAIT);
	}
}

void GpioLeds::expired(k_timer *)
{
	GpioLeds &self = g_led;  // the only instance
	const k_spinlock_key_t key = k_spin_lock(&self.lock_);
	if (self.steps_[self.index_].duration_ms != 0) {
		++self.index_;
		self.run_step_locked();
	}
	k_spin_unlock(&self.lock_, key);
}

int GpioLeds::init()
{
	int result = 0;
	for (const gpio_dt_spec &led : g_leds) {
		if (!gpio_is_ready_dt(&led)) {
			result = -ENODEV;
			continue;
		}
		const int rc = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
		if (rc != 0) {
			result = rc;
		}
	}
	k_timer_init(&timer_, expired, nullptr);
	ready_ = result == 0;
	return result;
}

void GpioLeds::set(LedPattern pattern)
{
	if (!ready_) {
		return;
	}
	const Step *steps = kOff;
	switch (pattern) {
	case LedPattern::BootFlash:
		steps = kBootFlash;
		break;
	case LedPattern::BatteryWarning:
		steps = kBatteryWarning;
		break;
	case LedPattern::Off:
		break;
	}
	k_timer_stop(&timer_);
	const k_spinlock_key_t key = k_spin_lock(&lock_);
	steps_ = steps;
	index_ = 0;
	run_step_locked();
	k_spin_unlock(&lock_, key);
}

} // namespace

Leds &led_adapter()
{
	return g_led;
}

} // namespace xbike::app
