// L2 (FW3.14): the grip adapter (src/adapters/grip_gpio.cpp) on native_sim, O (D6) and E (D7) being gpio_emul
// pins, during a bench ride: the bench fake reed (src/adapters/reed_fake.cpp) pedals, the real event queue, app
// thread and AppCore handle everything, and a stub display records what each frame showed.
//
// The script of the fake reed: 20 s idle, 60 s at 60 rpm (ACTIVE from 21 s, LEVEL? until about 36 s), 60 s at
// 90 rpm, 15 s stop, 120 s at 80 rpm (the last pulse at 274.25 s), 30 s idle, then again from 325 s. The ride
// ends 40 s after the last pulse here (AppConfig below), so the device is IDLE from about 315 s to 325 s.
//
// The hands are a k_timer (ISR context on native_sim, like the real pin interrupt) that pulls O low for 2 ms
// every 100 ms. gpio_emul calls the adapter's callback from inside gpio_emul_input_set(). With the pull-up on,
// gpio_emul holds the input HIGH; the timer drives it LOW and back HIGH.
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <cstdint>

#include <xbike/app_core.h>
#include <xbike/ticks.h>

#include "adapters/grip.h"
#include "adapters/reed.h"
#include "app_thread.h"
#include "event_queue.h"

using namespace xbike;
using namespace xbike::app;

namespace {

constexpr std::uint64_t kSecond = kTicksPerSecond;

const gpio_dt_spec kOut = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_grip), out_gpios);
const gpio_dt_spec kEn = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_grip), en_gpios);

gpio_flags_t out_flags()
{
	gpio_flags_t f = 0;
	zassert_ok(gpio_emul_flags_get(kOut.port, kOut.pin, &f));
	return f;
}
bool e_high() { return gpio_emul_output_get(kEn.port, kEn.pin) == 1; }
bool o_pull_up() { return (out_flags() & GPIO_PULL_UP) != 0; }
bool o_interrupt() { return (out_flags() & GPIO_INT_ENABLE) != 0; }

// ---- stub adapters (called on the app thread) --------------------------------------------------

class RecBle final : public BleCycling {
 public:
	int init(EventQueue &) override { return 0; }
	void notify_csc(const NotifyCsc &) override { ++csc_count; }
	void notify_cps(const NotifyCps &) override { ++cps_count; }
	void set_battery_level(std::uint8_t) override {}
	void set_battery_status(const SetBatteryStatus &) override {}
	void adv_start(std::uint16_t) override {}
	void adv_stop() override {}
	void disconnect_all() override {}

	volatile std::uint32_t csc_count = 0, cps_count = 0;
};

class NoStore final : public Store {
 public:
	StoredState load() override { return StoredState{}; }
	void persist_level(const PersistLevel &) override {}
	void persist_crash_loop(const PersistCrashLoop &) override {}
	void journal_persist(const JournalPersist &) override {}
};

class NoLeds final : public Leds {
 public:
	int init() override { return 0; }
	void set(LedPattern) override {}
};

class NoPower final : public Power {
 public:
	void init_early() override {}
	BootPower measure_boot() override { return BootPower{3900, false, false}; }
	int init(EventQueue &) override { return 0; }
	void sample_battery() override {}
	void enter_low_battery() override {}
};

class NoWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override {}
};

AppConfig ride_config()
{
	AppConfig c;
	c.activity.idle_timeout_ticks = 40 * kSecond;  // IDLE between two cycles of the script
	return c;
}

RecBle g_ble;
NoStore g_store;
NoLeds g_leds;
NoPower g_power;
NoWatchdog g_watchdog;
AppCore g_core(ride_config());

// The display: what each frame showed (read from the core on the app thread, where the frame is handed over).
class RecDisplay final : public Display {
 public:
	int init() override { return 0; }
	void write_frame(const Framebuffer &) override
	{
		const UiView &v = g_core.ui_view();
		const bool celebrating = v.screen == UiScreen::Celebrate;
		if (celebrating) {
			++celebrate_frames;
			if (!last_celebrating) {
				++celebrations;
			}
		}
		last_celebrating = celebrating;
		++frames;
	}
	void set_power(UiBrightness) override {}
	bool wait_idle(std::int32_t) override { return true; }

	volatile std::uint32_t frames = 0, celebrate_frames = 0, celebrations = 0;
	bool last_celebrating = false;
};
RecDisplay g_display;

atomic_t g_grip_events;
void observe(const Event &e)
{
	if (e.type == EventType::GripEdge) {
		atomic_inc(&g_grip_events);
	}
}

// ---- the hands: O low for 2 ms every 100 ms, from an ISR ---------------------------------------

int g_pulses_left = 0;
bool g_low = false;
K_SEM_DEFINE(g_train_done, 0, 1);

void hands_fire(k_timer *timer)
{
	g_low = !g_low;
	(void)gpio_emul_input_set(kOut.port, kOut.pin, g_low ? 0 : 1);
	if (g_low) {
		k_timer_start(timer, K_MSEC(2), K_NO_WAIT);
		return;
	}
	if (--g_pulses_left <= 0) {
		k_sem_give(&g_train_done);
		return;
	}
	k_timer_start(timer, K_MSEC(98), K_NO_WAIT);
}
K_TIMER_DEFINE(g_hands_timer, hands_fire, nullptr);

// Both hands on for `pulses` periods of 100 ms; returns when the hands let go.
void hold_grips(int pulses)
{
	g_pulses_left = pulses;
	g_low = false;
	k_timer_start(&g_hands_timer, K_MSEC(100), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_train_done, K_SECONDS(60)), "the pulse train did not finish");
	k_sleep(K_MSEC(20));  // the app thread drains the queue
}

void sleep_until(std::uint64_t t0, std::uint64_t at_ms)
{
	const std::uint64_t at = t0 + at_ms * kSecond / 1000;
	const std::uint64_t now = now_ticks();
	if (at > now) {
		k_sleep(K_TICKS(static_cast<k_ticks_t>(at - now)));
	}
}

std::uint64_t g_t0 = 0;

void *grip_setup(void)
{
	zassert_true(gpio_is_ready_dt(&kOut));
	Adapters a;
	a.ble = &g_ble;
	a.store = &g_store;
	a.led = &g_leds;
	a.power = &g_power;
	a.watchdog = &g_watchdog;
	a.display = &g_display;
	a.grip = &grip_adapter();
	static AppThread app(g_core, event_queue(), a);
	app.init();
	app.set_observer(observe);
	app.start();
	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false},
								  StoredState{}))));
	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));
	k_sleep(K_MSEC(50));
	zassert_equal(g_core.state(), DeviceState::Idle);
	// main()'s order: the grips after the Boot event, the reed with them.
	zassert_ok(grip_adapter().init(event_queue()));
	g_t0 = now_ticks();
	zassert_ok(reed_adapter().init(event_queue()));
	return nullptr;
}

} // namespace

ZTEST_SUITE(grip, nullptr, grip_setup, nullptr, nullptr, nullptr);

// Defined first on purpose: the tests follow one ride, in time order.
ZTEST(grip, test_a_board_off_and_edges_ignored_before_the_ride)
{
	sleep_until(g_t0, 5000);
	zassert_equal(g_core.state(), DeviceState::Idle);
	zassert_false(e_high(), "E is LOW while IDLE");
	zassert_false(o_pull_up(), "no pull-up on O while IDLE");
	zassert_false(o_interrupt(), "no interrupt on O while IDLE");
	hold_grips(30);
	zassert_equal(atomic_get(&g_grip_events), 0, "no edge is posted while the board is off");
	zassert_equal(g_display.celebrations, 0u);
}

ZTEST(grip, test_b_a_hold_during_the_ride_shows_the_animation_once)
{
	sleep_until(g_t0, 22000);
	zassert_equal(g_core.state(), DeviceState::Active);
	zassert_true(e_high(), "E is HIGH while ACTIVE");
	zassert_true(o_pull_up(), "the pull-up is on while ACTIVE");
	zassert_true(o_interrupt());
	// LEVEL? is on top until about 36 s; then the ride screen.
	sleep_until(g_t0, 40000);
	zassert_equal(g_core.ui_view().screen, UiScreen::Ride);
	hold_grips(30);  // 3 s of both hands
	zassert_true(atomic_get(&g_grip_events) >= 60, "every edge of the train reached the core");
	k_sleep(K_SECONDS(3));
	zassert_equal(g_display.celebrations, 1u, "one celebration");
	zassert_equal(g_display.celebrate_frames, static_cast<std::uint32_t>(kCelebrateSteps),
		      "one frame per step");
	zassert_equal(g_core.ui_view().screen, UiScreen::Ride, "the ride screen again");
	zassert_equal(event_queue().lost(), 0u);
}

ZTEST(grip, test_c_a_second_hold_within_10_minutes_shows_nothing)
{
	sleep_until(g_t0, 60000);
	const std::uint32_t frames = g_display.celebrate_frames;
	hold_grips(30);
	k_sleep(K_SECONDS(3));
	zassert_equal(g_display.celebrations, 1u, "no second celebration");
	zassert_equal(g_display.celebrate_frames, frames);
	zassert_true(e_high());
}

ZTEST(grip, test_d_the_board_goes_off_when_the_ride_ends)
{
	sleep_until(g_t0, 318000);
	zassert_equal(g_core.state(), DeviceState::Idle);
	zassert_false(e_high(), "E is LOW again once IDLE");
	zassert_false(o_pull_up());
	zassert_false(o_interrupt());
	const atomic_val_t before = atomic_get(&g_grip_events);
	hold_grips(30);
	zassert_equal(atomic_get(&g_grip_events), before, "no edge while IDLE");
	zassert_equal(g_display.celebrations, 1u);
	// The next cycle of the script pedals again from 325 s: the board is powered again.
	sleep_until(g_t0, 327500);
	zassert_equal(g_core.state(), DeviceState::Active);
	zassert_true(e_high());
	zassert_true(g_ble.csc_count > 100u);
	zassert_equal(event_queue().lost(), 0u);
}
