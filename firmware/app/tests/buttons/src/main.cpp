// L2: the real buttons adapter (src/adapters/buttons_gpio.cpp) on native_sim with two emulated GPIO
// pins, beside the real reed adapter, the real event queue, app thread and AppCore
// (docs/firmware-architecture.md 8.1; catalogue 7.4 U13, U15, U16, U30).
//
// ORDER DEPENDENCY: the tests share one adapter, one queue and one AppCore and run in definition
// order. test_a is the only one that calls initial_state() and init() (so it must run first and
// leaves every button released and the interrupts enabled); test_b posts the Boot event (display
// off, level 5) and must precede the tests that press buttons; the rest only need a released
// start, which each of them leaves behind.
//
// gpio_emul calls the interrupt callbacks from inside gpio_emul_input_set(), in the caller's
// context. The real pins are driven from an interrupt, so the test drives them from a k_timer
// expiry function (ISR context on native_sim): the adapters' `post_event_from_isr` assert holds.
// The SENSE/PORT-event mechanism itself (devicetree `sense-edge-mask`) is nRF-specific and is NOT
// exercised here: gpio_emul has no GPIOTE channels. It is a build-time check in buttons_gpio.cpp
// (static_assert on the generated devicetree of the release image).
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <cstdint>

#include <xbike/app_core.h>
#include <xbike/ticks.h>

#include "adapters/buttons.h"
#include "adapters/display.h"
#include "adapters/reed.h"
#include "app_thread.h"
#include "event_queue.h"

using namespace xbike;
using namespace xbike::app;

namespace {

enum Line : int { kUp = 0, kDown = 1, kReed = 2, kLines = 3 };

const gpio_dt_spec kPin[kLines] = {
	GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_buttons), up_gpios),
	GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_buttons), down_gpios),
	GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_reed), gpios),
};

// Physical levels. A button (and the reed) pulls its line LOW when pressed (closed).
constexpr int kReleased = 1;
constexpr int kPressed = 0;

// ---- stub adapters (called on the app thread) --------------------------------------------------

class RecBle final : public BleCycling {
 public:
	int init(EventQueue &) override { return 0; }
	void notify_csc(const NotifyCsc &) override {}
	void notify_cps(const NotifyCps &) override {}
	void set_battery_level(std::uint8_t) override {}
	void set_battery_status(const SetBatteryStatus &) override {}
	void adv_start(std::uint16_t) override {}
	void adv_stop() override {}
	void disconnect_all() override {}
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

// Counts the feeds: the app thread feeds the watchdog after every loop pass, so a growing count
// proves that it still runs.
class CountingWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override { atomic_inc(&feeds); }
	atomic_t feeds = ATOMIC_INIT(0);
};

// Records what the core told the display (the stub of the FW3.6 adapter).
class RecDisplay final : public Display {
 public:
	int init() override { return 0; }
	void write_frame(const Framebuffer &) override { ++frames; }
	bool wait_idle(std::int32_t) override { return true; }
	void set_power(UiBrightness level) override
	{
		if (powers < kMaxPowers) {
			power[powers] = level;
		}
		++powers;
	}
	static constexpr std::size_t kMaxPowers = 16;
	UiBrightness power[kMaxPowers] = {};
	volatile std::size_t powers = 0;
	volatile std::size_t frames = 0;
};

RecBle g_ble;
NoStore g_store;
NoLeds g_leds;
NoPower g_power;
CountingWatchdog g_watchdog;
RecDisplay g_display;
AppCore g_core;

// ---- the events as the app thread saw them -------------------------------------------------------

constexpr std::size_t kMaxSeen = 24576;
struct Seen {
	std::uint64_t ticks;
	int line;  // kUp, kDown or kReed
	bool pressed;
};
Seen g_seen[kMaxSeen];
atomic_t g_seen_n;

void observe(const Event &e)
{
	int line;
	bool pressed;
	if (e.type == EventType::ButtonEdge) {
		line = e.button.button == ButtonId::Up ? kUp : kDown;
		pressed = e.button.pressed;
	} else if (e.type == EventType::ReedEdge) {
		line = kReed;
		pressed = e.reed.closed;
	} else {
		return;
	}
	const auto i = static_cast<std::size_t>(atomic_get(&g_seen_n));
	if (i < kMaxSeen) {
		g_seen[i] = Seen{e.ticks, line, pressed};
	}
	atomic_inc(&g_seen_n);
}

std::size_t seen_count() { return static_cast<std::size_t>(atomic_get(&g_seen_n)); }

void reset_seen()
{
	k_sleep(K_MSEC(20));  // let the app thread drain whatever is still queued
	atomic_set(&g_seen_n, 0);
}

// ---- the scripted pins: level changes applied from an ISR ------------------------------------

struct Step {
	std::uint32_t delay_ticks;  // since the previous step; 0 = in the same interrupt as the previous
	std::uint8_t line;
	std::uint8_t level;  // physical level to apply
};
struct Stamp {
	std::uint64_t before, after;  // now_ticks() around the gpio_emul_input_set() that made the edge
};
constexpr std::size_t kMaxSteps = kMaxSeen;
Step g_script[kMaxSteps];
Stamp g_stamp[kMaxSteps];
std::size_t g_len, g_pos;
K_SEM_DEFINE(g_script_done, 0, 1);

void script_fire(k_timer *timer)
{
	do {
		const Step &s = g_script[g_pos];
		g_stamp[g_pos].before = now_ticks();
		gpio_emul_input_set(kPin[s.line].port, kPin[s.line].pin, s.level);
		g_stamp[g_pos].after = now_ticks();
		++g_pos;
	} while (g_pos < g_len && g_script[g_pos].delay_ticks == 0);
	if (g_pos >= g_len) {
		k_sem_give(&g_script_done);
		return;
	}
	k_timer_start(timer, K_TICKS(g_script[g_pos].delay_ticks), K_NO_WAIT);
}
K_TIMER_DEFINE(g_script_timer, script_fire, nullptr);

void run_script()
{
	g_pos = 0;
	k_timer_start(&g_script_timer, K_TICKS(g_script[0].delay_ticks > 0 ? g_script[0].delay_ticks : 1),
		      K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_HOURS(2)), "script did not finish");
	k_sleep(K_MSEC(20));  // the app thread drains the queue
}

void add(std::uint32_t delay, int line, int level)
{
	zassert_true(g_len < kMaxSteps);
	g_script[g_len++] = Step{delay, static_cast<std::uint8_t>(line), static_cast<std::uint8_t>(level)};
}

constexpr std::uint32_t ms(std::uint32_t m) { return m * kTicksPerSecond / 1000; }

// One press with contact bounce on both transitions, ending released:
//   LOW HIGH LOW HIGH LOW (bounce, 1-3 ticks apart), held 50 ms, HIGH LOW HIGH (bounce), idle gap.
// 8 edges. `i` varies the bounce widths a little.
void add_bouncy_press(int line, int i)
{
	add(ms(30) + static_cast<std::uint32_t>(i % 7), line, kPressed);
	add(1 + i % 3, line, kReleased);
	add(2, line, kPressed);
	add(1 + (i + 1) % 3, line, kReleased);
	add(3, line, kPressed);
	add(ms(50), line, kReleased);
	add(2, line, kPressed);
	add(1 + i % 2, line, kReleased);
}

void boot_core()
{
	StoredState stored;
	stored.level = 5;
	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false}, stored))));
	k_sleep(K_MSEC(50));
	zassert_equal(g_core.state(), DeviceState::Idle);
}

void *buttons_setup(void)
{
	for (int i = 0; i < kLines; ++i) {
		zassert_true(gpio_is_ready_dt(&kPin[i]));
		// gpio_emul_input_set needs an input; the adapters configure the same pins again.
		zassert_ok(gpio_pin_configure_dt(&kPin[i], GPIO_INPUT));
		zassert_ok(gpio_emul_input_set(kPin[i].port, kPin[i].pin, kReleased));
	}
	zassert_ok(reed_adapter().init(event_queue()));
	// Configures the button pins (once; the emulated pull-up forces the level high, which is what
	// the released buttons are). Later initial_state() calls only read.
	zassert_false(buttons_adapter().initial_state().up_pressed);

	Adapters a;
	a.ble = &g_ble;
	a.store = &g_store;
	a.led = &g_leds;
	a.power = &g_power;
	a.watchdog = &g_watchdog;
	a.display = &g_display;
	static AppThread app(g_core, event_queue(), a);
	app.init();
	app.set_observer(observe);
	app.start();
	return nullptr;
}

} // namespace

ZTEST_SUITE(buttons, nullptr, buttons_setup, nullptr, nullptr, nullptr);

// U15, U16 and the boot-level race. Defined first on purpose: it is the one test that calls
// initial_state() and init(), in the order main() does, and the core's state starts clean.
ZTEST(buttons, test_a_held_at_boot_is_reported_and_a_change_before_init_is_posted_once)
{
	ButtonInput &b = buttons_adapter();

	// Both held at power-up (U16).
	gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, kPressed);
	gpio_emul_input_set(kPin[kDown].port, kPin[kDown].pin, kPressed);
	ButtonsState s = b.initial_state();
	zassert_true(s.up_pressed);
	zassert_true(s.down_pressed);

	// One held (U15).
	gpio_emul_input_set(kPin[kDown].port, kPin[kDown].pin, kReleased);
	s = b.initial_state();
	zassert_true(s.up_pressed);
	zassert_false(s.down_pressed);

	// Between the last read and init() (interrupts still off, nothing can be posted): UP bounces
	// away and back (net: still held, nothing to tell), DOWN is pressed (net change).
	gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, kReleased);
	gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, kPressed);
	gpio_emul_input_set(kPin[kDown].port, kPin[kDown].pin, kPressed);
	k_sleep(K_MSEC(20));
	zassert_equal(seen_count(), 0u, "an event before the interrupts were enabled");

	zassert_ok(b.init(event_queue()));
	k_sleep(K_MSEC(20));
	// Exactly one correcting edge: DOWN pressed. Not a doubled UP, not a missing DOWN.
	zassert_equal(seen_count(), 1u, "correcting edges: %zu", seen_count());
	zassert_equal(g_seen[0].line, kDown);
	zassert_true(g_seen[0].pressed);

	// From now on the interrupts do the work: releasing DOWN is one more edge.
	g_len = 0;
	add(1, kDown, kReleased);
	run_script();
	zassert_equal(seen_count(), 2u);
	zassert_equal(g_seen[1].line, kDown);
	zassert_false(g_seen[1].pressed);
	g_len = 0;
	add(1, kUp, kReleased);
	run_script();
	zassert_equal(seen_count(), 3u);
	zassert_equal(g_seen[2].line, kUp);
	zassert_false(g_seen[2].pressed);
}

// End to end with the real AppCore and the stub display (U7, U8): a press while the display is
// off only wakes it (DisplayPower{Full}, level unchanged); the next press steps the level.
ZTEST(buttons, test_b_first_press_wakes_the_display_the_next_changes_the_level)
{
	boot_core();
	zassert_equal(g_core.ui_view().level, 5);
	k_sleep(K_MSEC(1600));  // the boot mark (1.5 s, dimmed) is over: the display is dark
	zassert_equal(g_core.ui_view().brightness, UiBrightness::Off);
	const std::size_t powers_before = g_display.powers;
	reset_seen();

	g_len = 0;
	add(ms(100), kUp, kPressed);
	add(ms(1), kUp, kReleased);  // bounce
	add(2, kUp, kPressed);
	add(ms(60), kUp, kReleased);
	run_script();
	k_sleep(K_MSEC(300));  // debounce + chord window

	zassert_equal(g_display.powers, powers_before + 1, "display power commands: %zu",
		      g_display.powers - powers_before);
	zassert_equal(g_display.power[powers_before], UiBrightness::Full);
	zassert_equal(g_core.ui_view().brightness, UiBrightness::Full);
	zassert_equal(g_core.ui_view().level, 5, "the waking press must not change the level");

	g_len = 0;
	add(ms(500), kUp, kPressed);
	add(ms(60), kUp, kReleased);
	run_script();
	k_sleep(K_MSEC(300));
	zassert_equal(g_core.ui_view().level, 6, "the next press steps the level up");
	zassert_equal(g_display.powers, powers_before + 1, "no further power command");

	g_len = 0;
	add(ms(500), kDown, kPressed);
	add(ms(60), kDown, kReleased);
	run_script();
	k_sleep(K_MSEC(300));
	zassert_equal(g_core.ui_view().level, 5, "DOWN steps it back");
}

// 500 presses with bounce on each button: 4000 edges per button, in order, once, with the
// timestamp taken inside the ISR, the right id and the right level.
static void check_500_presses(int line)
{
	reset_seen();
	g_len = 0;
	for (int i = 0; i < 500; ++i) {
		add_bouncy_press(line, i);
	}
	zassert_equal(g_len, 4000u);
	const std::uint32_t lost_before = event_queue().lost();
	run_script();

	zassert_equal(event_queue().lost(), lost_before, "events lost");
	zassert_equal(seen_count(), 4000u);
	std::uint64_t last = 0;
	for (std::size_t k = 0; k < 4000; ++k) {
		zassert_equal(g_seen[k].line, line, "edge %zu: wrong button", k);
		zassert_equal(g_seen[k].pressed, g_script[k].level == kPressed, "edge %zu: wrong level", k);
		zassert_true(g_seen[k].ticks > last, "edge %zu: time not increasing", k);
		last = g_seen[k].ticks;
		zassert_true(g_seen[k].ticks >= g_stamp[k].before && g_seen[k].ticks <= g_stamp[k].after,
			     "edge %zu: timestamp not taken in the ISR", k);
	}
}

ZTEST(buttons, test_c_500_bouncy_presses_on_up_arrive_in_order)
{
	check_500_presses(kUp);
}

ZTEST(buttons, test_d_500_bouncy_presses_on_down_arrive_in_order)
{
	check_500_presses(kDown);
}

// A button held for a simulated hour: one edge when pressed, none while held, one when released.
ZTEST(buttons, test_e_button_held_for_an_hour_produces_no_events)
{
	reset_seen();
	g_len = 0;
	add(ms(10), kUp, kPressed);
	run_script();
	zassert_equal(seen_count(), 1u);
	zassert_true(g_seen[0].pressed);

	const std::uint32_t lost_before = event_queue().lost();
	k_sleep(K_HOURS(1));
	zassert_equal(seen_count(), 1u, "events while the button was held: %zu", seen_count());
	zassert_equal(event_queue().lost(), lost_before);

	g_len = 0;
	add(ms(10), kUp, kReleased);
	run_script();
	zassert_equal(seen_count(), 2u);
	zassert_false(g_seen[1].pressed);
}

// U13/U16 at run time: both buttons pressed within a millisecond are two edges with the right
// ids, whether 0.5 ms apart or inside one interrupt.
ZTEST(buttons, test_f_both_buttons_within_a_millisecond_are_two_edges)
{
	reset_seen();
	g_len = 0;
	add(ms(100), kUp, kPressed);
	add(ms(1) / 2, kDown, kPressed);
	add(ms(300), kUp, kReleased);
	add(ms(1) / 2, kDown, kReleased);
	// Same interrupt: DOWN first, then UP, nothing between.
	add(ms(300), kDown, kPressed);
	add(0, kUp, kPressed);
	add(ms(300), kDown, kReleased);
	add(0, kUp, kReleased);
	const std::size_t n = g_len;
	run_script();

	zassert_equal(seen_count(), n);
	for (std::size_t k = 0; k < n; ++k) {
		zassert_true(g_seen[k].ticks >= g_stamp[k].before && g_seen[k].ticks <= g_stamp[k].after,
			     "edge %zu: timestamp not taken in the ISR", k);
	}
	// Edges 0..3 come from separate interrupts: in script order. Edges 4..7 are two pairs, each
	// from ONE interrupt. gpio_emul fires in call order (DOWN then UP), but on hardware the PORT
	// handler walks the pending pins in ascending pin number (UP P0.03 before DOWN P0.28), so the
	// order inside a pair is not causal and not asserted: only the set of (id, level). That is
	// harmless: the core debounces each key by timestamp.
	for (std::size_t k = 0; k < 4; ++k) {
		zassert_equal(g_seen[k].line, g_script[k].line, "edge %zu: wrong id", k);
		zassert_equal(g_seen[k].pressed, g_script[k].level == kPressed, "edge %zu: wrong level", k);
	}
	for (std::size_t k = 4; k < n; k += 2) {
		for (std::size_t j = k; j < k + 2; ++j) {
			bool found = false;
			for (std::size_t m = k; m < k + 2; ++m) {
				found |= g_seen[j].line == g_script[m].line &&
					 g_seen[j].pressed == (g_script[m].level == kPressed);
			}
			zassert_true(found, "edge %zu: not one of the pair's (id, level)", j);
		}
		zassert_not_equal(g_seen[k].line, g_seen[k + 1].line, "pair %zu: same id twice", k);
	}
}

// U30: UP chatters at 1 kHz for 10 simulated seconds while the reed turns at 60 rpm. The app
// thread keeps running (the watchdog keeps being fed), every reed edge arrives, and nothing is
// lost: the thread drains faster than the line chatters.
ZTEST(buttons, test_g_1khz_chatter_does_not_starve_the_app_or_the_reed)
{
	reset_seen();
	g_len = 0;
	// 10000 chatter edges at 1 ms (1000 per second, ending released), with a reed pulse every
	// second: it closes in the interrupt of chatter edge 500 and opens in that of edge 505.
	for (int sec = 0; sec < 10; ++sec) {
		for (int i = 0; i < 1000; ++i) {
			add(ms(1), kUp, i % 2 ? kReleased : kPressed);
			if (i == 500) {
				add(0, kReed, kPressed);
			} else if (i == 505) {
				add(0, kReed, kReleased);
			}
		}
	}
	const std::size_t n = g_len;
	zassert_true(n < kMaxSteps);
	const std::uint32_t lost_before = event_queue().lost();
	const atomic_val_t feeds_before = atomic_get(&g_watchdog.feeds);
	run_script();

	zassert_true(atomic_get(&g_watchdog.feeds) - feeds_before > 1000, "the app thread stalled");
	std::size_t reed_edges = 0;
	for (std::size_t k = 0; k < seen_count(); ++k) {
		reed_edges += g_seen[k].line == kReed ? 1 : 0;
	}
	zassert_equal(reed_edges, 20u, "reed edges that got through");
	zassert_equal(seen_count() + (event_queue().lost() - lost_before), n);
	zassert_equal(event_queue().used(), 0u);
}

// U30, worst case: 100 edges inside one interrupt, faster than the queue drains. The ISR never
// blocks, the overflow is counted, the accepted edges are the start of the burst in order, and a
// reed pulse and a button press right after it still get through.
static void burst_fire(k_timer *)
{
	for (int i = 0; i < 100; ++i) {
		gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, i % 2 == 0 ? kPressed : kReleased);
	}
	k_sem_give(&g_script_done);
}
K_TIMER_DEFINE(g_burst_timer, burst_fire, nullptr);

ZTEST(buttons, test_h_burst_is_counted_and_a_dropped_release_is_resynced)
{
	reset_seen();
	const std::uint32_t lost_before = event_queue().lost();
	k_timer_start(&g_burst_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_SECONDS(5)));
	k_sleep(K_MSEC(10));  // the queue drains; the resync work item (50 ms) has not run yet

	const std::uint32_t lost = event_queue().lost() - lost_before;
	// The queue holds `depth` events, plus the first one goes straight to the waiting app thread.
	zassert_true(lost >= static_cast<std::uint32_t>(100 - CONFIG_XBIKE_EVENT_QUEUE_DEPTH - 1), "lost %u",
		     lost);
	const std::size_t accepted = seen_count();
	zassert_equal(accepted + lost, 100u);
	for (std::size_t k = 0; k < accepted; ++k) {
		zassert_equal(g_seen[k].line, kUp);
		zassert_equal(g_seen[k].pressed, k % 2 == 0, "accepted edge %zu out of order", k);
	}
	// The burst ended on a release (the 100th edge) and that edge was dropped: the core was last
	// told "pressed" (accepted is odd, the last accepted edge is a press) and no real edge follows.
	zassert_true(g_seen[accepted - 1].pressed, "the last accepted edge should be a press");
	zassert_equal(event_queue().used(), 0u);

	// Without any further edge the resync item posts the pin's current level: the release.
	k_sleep(K_MSEC(200));
	zassert_equal(seen_count(), accepted + 1, "no resync edge arrived");
	zassert_equal(g_seen[accepted].line, kUp);
	zassert_false(g_seen[accepted].pressed, "the resync must report the release");
	k_sleep(K_MSEC(500));
	zassert_equal(seen_count(), accepted + 1, "the resync repeated although the post succeeded");

	// Still alive: a reed pulse and a press go through.
	reset_seen();
	const std::uint32_t lost_after = event_queue().lost();
	g_len = 0;
	add(ms(10), kReed, kPressed);
	add(ms(5), kReed, kReleased);
	add(ms(10), kDown, kPressed);
	add(ms(50), kDown, kReleased);
	run_script();
	zassert_equal(seen_count(), 4u);
	zassert_equal(g_seen[0].line, kReed);
	zassert_equal(g_seen[2].line, kDown);
	zassert_equal(event_queue().lost(), lost_after);
}
