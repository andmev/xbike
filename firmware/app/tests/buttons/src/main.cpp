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
//
// Contact bounce: the adapter does not read the level in the interrupt. Every edge (re)starts that
// pin's settle timer (CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US); when it fires the settled level is posted
// if it differs from the last level posted, stamped with the burst's FIRST edge (edge_settle.h).
// The nRF failure the reed met on the bike (the handler runs during a bounce, reads the wrong
// level, and the line then settles with no further event) is reproduced with silent steps: a level
// change made with the pin's interrupt off, which gpio_emul does not report, like a LATCH bit the
// nRF driver wipes.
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
	bool silent = false;  // apply it without an interrupt (see the header comment)
};
struct Stamp {
	std::uint64_t before, after;  // now_ticks() around the gpio_emul_input_set() that made the edge
};
constexpr std::size_t kMaxSteps = kMaxSeen;
Step g_script[kMaxSteps];
Stamp g_stamp[kMaxSteps];
std::size_t g_len, g_pos;
K_SEM_DEFINE(g_script_done, 0, 1);

// A level change the adapter gets no interrupt for.
void drive_silently(int line, int level)
{
	(void)gpio_pin_interrupt_configure_dt(&kPin[line], GPIO_INT_DISABLE);
	gpio_emul_input_set(kPin[line].port, kPin[line].pin, level);
	(void)gpio_pin_interrupt_configure_dt(&kPin[line], GPIO_INT_EDGE_BOTH);
}

void script_fire(k_timer *timer)
{
	do {
		const Step &s = g_script[g_pos];
		g_stamp[g_pos].before = now_ticks();
		if (s.silent) {
			drive_silently(s.line, s.level);
		} else {
			gpio_emul_input_set(kPin[s.line].port, kPin[s.line].pin, s.level);
		}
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

void add(std::uint32_t delay, int line, int level, bool silent = false)
{
	zassert_true(g_len < kMaxSteps);
	g_script[g_len++] = Step{delay, static_cast<std::uint8_t>(line), static_cast<std::uint8_t>(level),
				 silent};
}

// The adapter's settle time in ticks (buttons_gpio.cpp: the same rounding up).
constexpr std::uint64_t kSettleTicks =
	(static_cast<std::uint64_t>(CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US) * kTicksPerSecond + 999999U) /
	1000000U;

// A contact change of `line` to `level` the way the nRF driver delivered the reed's on the bike:
// the line changes with no interrupt yet, the one interrupt runs during a bounce back to the old
// level, and the line settles at `level` with no further interrupt. Reading the level in that
// interrupt gives the OLD level. Returns the index of the step that made the interrupt.
std::size_t add_nrf_change(std::uint32_t gap, int line, int level)
{
	add(gap, line, level, true);
	const std::size_t first = g_len;
	add(1, line, level == kPressed ? kReleased : kPressed);
	add(1, line, level, true);
	return first;
}

constexpr std::uint32_t ms(std::uint32_t m) { return m * kTicksPerSecond / 1000; }

// One press with contact bounce on both transitions, ending released:
//   LOW HIGH LOW HIGH LOW (bounce, 1-3 ticks apart), held 50 ms, HIGH LOW HIGH (bounce), idle gap.
// 8 edges; steps 0 and 5 are the first edges of the press and of the release. `i` varies the bounce
// widths a little.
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

// 500 presses with bounce on each button (4000 edges per button): each press arrives as exactly
// one press and one release, in order, stamped with the time of its first edge (taken in the ISR),
// with the right id. The bounce posts nothing.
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
	zassert_equal(seen_count(), 1000u, "events: %zu", seen_count());
	std::uint64_t last = 0;
	for (std::size_t k = 0; k < 1000; ++k) {
		zassert_equal(g_seen[k].line, line, "edge %zu: wrong button", k);
		zassert_equal(g_seen[k].pressed, k % 2 == 0, "edge %zu: wrong level", k);
		zassert_true(g_seen[k].ticks > last, "edge %zu: time not increasing", k);
		last = g_seen[k].ticks;
		const Stamp &st = g_stamp[8 * (k / 2) + (k % 2 == 0 ? 0 : 5)];
		zassert_true(g_seen[k].ticks >= st.before && g_seen[k].ticks <= st.after,
			     "edge %zu: not stamped at its first edge", k);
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
// thread keeps running (the watchdog keeps being fed) and every reed edge arrives. The chatter never
// leaves the line quiet for the settle time, so the line is read at the burst cap
// (CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US, edge_settle.h) and only a change is posted: at most one
// button edge per cap, each stamped at its burst's first edge and delivered no later than the cap
// after it. The chatter ends released, so the last button edge (if any) is a release. Nothing lost.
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

	// One feed per loop pass: at least one per reed edge, spread over the 10 s of chatter.
	zassert_true(atomic_get(&g_watchdog.feeds) - feeds_before >= 20, "the app thread stalled");
	std::size_t reed_edges = 0;
	for (std::size_t k = 0; k < seen_count(); ++k) {
		reed_edges += g_seen[k].line == kReed ? 1 : 0;
	}
	zassert_equal(reed_edges, 20u, "reed edges that got through");
	const std::size_t button_edges = seen_count() - reed_edges;
	constexpr std::uint64_t kCapTicks =
		(static_cast<std::uint64_t>(CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US) * kTicksPerSecond + 999999U) /
		1000000U;
	zassert_true(button_edges <= 10U * kTicksPerSecond / kCapTicks + 2U, "button edges: %zu",
		     button_edges);
	bool last_pressed = false;
	for (std::size_t k = 0; k < seen_count() && k < kMaxSeen; ++k) {
		if (g_seen[k].line == kUp) {
			zassert_not_equal(g_seen[k].pressed, last_pressed, "edge %zu repeats the level", k);
			last_pressed = g_seen[k].pressed;
		}
	}
	zassert_false(last_pressed, "the chatter ended released");
	zassert_equal(event_queue().lost(), lost_before);
	zassert_equal(event_queue().used(), 0u);
}

// U30, worst case: 100 edges inside one interrupt (a worst-case bounce). The adapter only restarts
// its settle timer, posts nothing from the interrupt, and the queue never fills: the burst ends
// released, which the core already knows, so nothing is posted at all.
static void burst_fire(k_timer *)
{
	for (int i = 0; i < 100; ++i) {
		gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, i % 2 == 0 ? kPressed : kReleased);
	}
	k_sem_give(&g_script_done);
}
K_TIMER_DEFINE(g_burst_timer, burst_fire, nullptr);

// Fills the queue from an ISR with edges the core ignores (DOWN released, which it already knows).
static void fill_fire(k_timer *)
{
	while (event_queue().post_from_isr(Event::of(now_ticks(), ButtonEdge{ButtonId::Down, false}))) {
	}
}
K_TIMER_DEFINE(g_fill_timer, fill_fire, nullptr);

// Presses UP, after arming g_fill_timer for the very tick at which the adapter's settle timer will
// fire: equal deadlines expire in the order they were started, so the queue is full when the
// settled press is posted, and the app thread cannot run between the two expiries.
static std::uint64_t g_press_at;
static void press_into_full_queue_fire(k_timer *)
{
	g_press_at = now_ticks();
	k_timer_start(&g_fill_timer, K_TIMEOUT_ABS_TICKS(static_cast<k_ticks_t>(g_press_at + kSettleTicks)),
		      K_NO_WAIT);
	gpio_emul_input_set(kPin[kUp].port, kPin[kUp].pin, kPressed);
	k_sem_give(&g_script_done);
}
K_TIMER_DEFINE(g_press_timer, press_into_full_queue_fire, nullptr);

ZTEST(buttons, test_h_burst_settles_and_a_dropped_edge_is_resynced)
{
	reset_seen();
	const std::uint32_t lost_before = event_queue().lost();
	k_timer_start(&g_burst_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_SECONDS(5)));
	k_sleep(K_MSEC(50));
	zassert_equal(seen_count(), 0u, "events from a burst that ended at the known level");
	zassert_equal(event_queue().lost(), lost_before);

	// The settled press finds the queue full and is dropped (counted).
	reset_seen();
	k_timer_start(&g_press_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_SECONDS(5)));
	k_sleep(K_MSEC(20));  // the queue drains; the resync work item (50 ms) has not run yet
	zassert_true(event_queue().lost() - lost_before >= 2u, "the press was not dropped");
	for (std::size_t k = 0; k < seen_count(); ++k) {
		zassert_equal(g_seen[k].line, kDown, "edge %zu: the dropped press got through", k);
	}
	const std::size_t fill = seen_count();
	zassert_true(fill > 0u);
	zassert_equal(event_queue().used(), 0u);

	// Without any further edge the resync item posts the pin's current level: the press.
	k_sleep(K_MSEC(200));
	zassert_equal(seen_count(), fill + 1, "no resync edge arrived");
	zassert_equal(g_seen[fill].line, kUp);
	zassert_true(g_seen[fill].pressed, "the resync must report the press");
	zassert_true(g_seen[fill].ticks >= g_press_at + ms(50));
	k_sleep(K_MSEC(500));
	zassert_equal(seen_count(), fill + 1, "the resync repeated although the post succeeded");

	// Still alive: the release, a reed pulse and a press go through.
	reset_seen();
	const std::uint32_t lost_after = event_queue().lost();
	g_len = 0;
	add(ms(10), kUp, kReleased);
	add(ms(10), kReed, kPressed);
	add(ms(10), kReed, kReleased);
	add(ms(10), kDown, kPressed);
	add(ms(50), kDown, kReleased);
	run_script();
	zassert_equal(seen_count(), 5u);
	zassert_equal(g_seen[0].line, kUp);
	zassert_false(g_seen[0].pressed);
	zassert_equal(g_seen[1].line, kReed);
	zassert_equal(g_seen[3].line, kDown);
	zassert_equal(event_queue().lost(), lost_after);
}

// The failure the reed met on the bike, on the buttons: the one interrupt of the press reads
// "released" and the one interrupt of the release reads "pressed". Reading the level in the
// interrupt posted "released, pressed": the press was lost and the core was left believing the
// button held, repeating. Settled: exactly one press and one release per button, each stamped at
// its interrupt.
ZTEST(buttons, test_i_press_and_release_misread_by_the_interrupt_are_posted_right)
{
	for (const int line : {kUp, kDown}) {
		reset_seen();
		g_len = 0;
		const std::size_t press = add_nrf_change(ms(50), line, kPressed);
		const std::size_t release = add_nrf_change(ms(80), line, kReleased);
		run_script();
		zassert_equal(seen_count(), 2u, "line %d: events %zu", line, seen_count());
		zassert_equal(g_seen[0].line, line);
		zassert_true(g_seen[0].pressed);
		zassert_true(g_seen[0].ticks >= g_stamp[press].before &&
			     g_seen[0].ticks <= g_stamp[press].after);
		zassert_equal(g_seen[1].line, line);
		zassert_false(g_seen[1].pressed);
		zassert_true(g_seen[1].ticks >= g_stamp[release].before &&
			     g_seen[1].ticks <= g_stamp[release].after);
	}
}

// Fast taps at 10 Hz (50 ms pressed, 50 ms released), every edge bouncing and every other one
// misread by its interrupt: 20 presses and 20 releases, in order, none lost.
ZTEST(buttons, test_j_fast_taps_at_10_hz_are_all_posted)
{
	reset_seen();
	g_len = 0;
	std::size_t first[40];
	for (std::size_t i = 0; i < 20; ++i) {
		if (i % 2 == 0) {
			first[2 * i] = add_nrf_change(ms(50), kDown, kPressed);
			first[2 * i + 1] = g_len;
			add(ms(50), kDown, kReleased);
			add(2, kDown, kPressed);
			add(1, kDown, kReleased);
		} else {
			first[2 * i] = g_len;
			add(ms(50), kDown, kPressed);
			add(1, kDown, kReleased);
			add(2, kDown, kPressed);
			first[2 * i + 1] = add_nrf_change(ms(50), kDown, kReleased);
		}
	}
	run_script();
	zassert_equal(seen_count(), 40u, "events: %zu", seen_count());
	for (std::size_t k = 0; k < 40; ++k) {
		zassert_equal(g_seen[k].line, kDown);
		zassert_equal(g_seen[k].pressed, k % 2 == 0, "edge %zu: wrong level", k);
		const Stamp &st = g_stamp[first[k]];
		zassert_true(g_seen[k].ticks >= st.before && g_seen[k].ticks <= st.after,
			     "edge %zu: not stamped at its first edge", k);
	}
}

// A chord with both lines bouncing at the same time, their bursts interleaved and UP's misread by
// its interrupt: each pin settles on its own, one press and one release per button.
ZTEST(buttons, test_k_both_buttons_bouncing_together_settle_independently)
{
	reset_seen();
	g_len = 0;
	add(ms(50), kUp, kPressed, true);
	add(1, kDown, kPressed);
	add(0, kUp, kReleased);  // UP's only interrupt reads "released"
	add(1, kDown, kReleased);
	add(1, kUp, kPressed, true);
	add(0, kDown, kPressed);
	add(ms(500), kDown, kReleased);
	add(1, kUp, kReleased);
	add(0, kDown, kPressed);
	add(1, kUp, kPressed);
	add(1, kDown, kReleased);
	add(0, kUp, kReleased);
	run_script();
	zassert_equal(seen_count(), 4u, "events: %zu", seen_count());
	int pressed[2] = {0, 0};
	int released[2] = {0, 0};
	for (std::size_t k = 0; k < 4; ++k) {
		(g_seen[k].pressed ? pressed : released)[g_seen[k].line] += 1;
		zassert_equal(g_seen[k].pressed, k < 2, "edge %zu: a release before both presses", k);
	}
	zassert_equal(pressed[kUp], 1);
	zassert_equal(pressed[kDown], 1);
	zassert_equal(released[kUp], 1);
	zassert_equal(released[kDown], 1);
}

// A held button whose release is misread by its interrupt: the core is told it was released, so
// the level stops changing at the release.
ZTEST(buttons, test_l_a_held_button_does_not_repeat_after_its_release)
{
	reset_seen();
	g_len = 0;
	add_nrf_change(ms(10), kDown, kPressed);
	add_nrf_change(ms(1500), kDown, kReleased);
	run_script();
	zassert_equal(seen_count(), 2u, "events: %zu", seen_count());
	zassert_true(g_seen[0].pressed);
	zassert_false(g_seen[1].pressed);
	k_sleep(K_MSEC(100));
	const auto level = g_core.ui_view().level;
	k_sleep(K_SECONDS(3));
	zassert_equal(g_core.ui_view().level, level, "the level changed after the release");
}
