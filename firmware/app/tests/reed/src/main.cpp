// L2: the real reed adapter (src/adapters/reed_gpio.cpp) on native_sim with an emulated GPIO pin
// (docs/firmware-architecture.md 8.1; catalogue 7.1 R2, R9, R10).
//
// gpio_emul calls the interrupt callbacks from inside gpio_emul_input_set(), in the caller's
// context. The real pin is driven from an interrupt, so the test drives it from k_timer expiry
// functions (ISR context on native_sim): the adapter's `post_event_from_isr` assert holds.
// The SENSE/PORT-event mechanism itself (devicetree `sense-edge-mask`) is nRF-specific and is NOT
// exercised here: gpio_emul has no GPIOTE channels. It is checked in the release build's devicetree.
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <cstdint>

#include <xbike/app_core.h>
#include <xbike/ticks.h>

#include "adapters/reed.h"
#include "app_thread.h"
#include "event_queue.h"

using namespace xbike;
using namespace xbike::app;

namespace {

const gpio_dt_spec kPin = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_reed), gpios);

// Physical levels. The reed pulls the line LOW when it closes.
constexpr int kHigh = 1;  // reed open
constexpr int kLow = 0;   // reed closed

// ---- stub adapters (called on the app thread) --------------------------------------------------

class RecBle final : public BleCycling {
 public:
	int init(EventQueue &) override { return 0; }
	void notify_csc(const NotifyCsc &c) override
	{
		last_csc = c;
		++csc_count;
	}
	void notify_cps(const NotifyCps &) override {}
	void set_battery_level(std::uint8_t) override {}
	void adv_start(std::uint16_t) override {}
	void adv_stop() override {}
	void disconnect_all() override {}

	volatile std::uint32_t csc_count = 0;
	NotifyCsc last_csc{};
	std::uint16_t crank_revs() const
	{
		return static_cast<std::uint16_t>(last_csc.bytes[1] | (last_csc.bytes[2] << 8));
	}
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

RecBle g_ble;
NoStore g_store;
NoLeds g_leds;
NoPower g_power;
NoWatchdog g_watchdog;
AppCore g_core;

// ---- the reed events as the app thread saw them -------------------------------------------------

constexpr std::size_t kMaxEdges = 2400;
struct Seen {
	std::uint64_t ticks;
	bool closed;
};
Seen g_seen[kMaxEdges];
atomic_t g_seen_n;

void observe(const Event &e)
{
	if (e.type != EventType::ReedEdge) {
		return;
	}
	const auto i = static_cast<std::size_t>(atomic_get(&g_seen_n));
	if (i < kMaxEdges) {
		g_seen[i] = Seen{e.ticks, e.reed.closed};
	}
	atomic_inc(&g_seen_n);
}

std::size_t seen_count() { return static_cast<std::size_t>(atomic_get(&g_seen_n)); }

void reset_seen()
{
	k_sleep(K_MSEC(20));  // let the app thread drain whatever is still queued
	atomic_set(&g_seen_n, 0);
}

// ---- the scripted pin: level changes applied from an ISR -------------------------------------

struct Step {
	std::uint32_t delay_ticks;  // since the previous step (>= 1)
	int level;                  // physical level to apply
};
struct Stamp {
	std::uint64_t before, after;  // now_ticks() around the gpio_emul_input_set() that made the edge
};
constexpr std::size_t kMaxSteps = 2400;
Step g_script[kMaxSteps];
Stamp g_stamp[kMaxSteps];
std::size_t g_len, g_pos;
K_SEM_DEFINE(g_script_done, 0, 1);

void script_fire(k_timer *timer)
{
	g_stamp[g_pos].before = now_ticks();
	gpio_emul_input_set(kPin.port, kPin.pin, g_script[g_pos].level);
	g_stamp[g_pos].after = now_ticks();
	if (++g_pos >= g_len) {
		k_sem_give(&g_script_done);
		return;
	}
	k_timer_start(timer, K_TICKS(g_script[g_pos].delay_ticks), K_NO_WAIT);
}
K_TIMER_DEFINE(g_script_timer, script_fire, nullptr);

void run_script()
{
	g_pos = 0;
	k_timer_start(&g_script_timer, K_TICKS(g_script[0].delay_ticks), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_HOURS(2)), "script did not finish");
	k_sleep(K_MSEC(20));  // the app thread drains the queue
}

// One pulse = closed for `closed` ticks, then open for `gap` ticks before the next one.
void add_pulse(std::uint32_t gap_before, std::uint32_t closed)
{
	g_script[g_len++] = Step{gap_before, kLow};
	g_script[g_len++] = Step{closed, kHigh};
}

constexpr std::uint32_t ms(std::uint32_t m) { return m * kTicksPerSecond / 1000; }

// ---- an instantaneous burst inside one ISR (R10) ---------------------------------------------

constexpr int kBurst = 100;
void burst_fire(k_timer *)
{
	for (int i = 0; i < kBurst; ++i) {
		gpio_emul_input_set(kPin.port, kPin.pin, i % 2 == 0 ? kLow : kHigh);
	}
	k_sem_give(&g_script_done);
}
K_TIMER_DEFINE(g_burst_timer, burst_fire, nullptr);

void *reed_setup(void)
{
	// The line idles open (high); gpio_emul starts low. Set it before the interrupt is enabled.
	zassert_true(gpio_is_ready_dt(&kPin));
	zassert_ok(gpio_pin_configure_dt(&kPin, GPIO_INPUT));  // gpio_emul_input_set needs an input
	zassert_ok(gpio_emul_input_set(kPin.port, kPin.pin, kHigh));
	zassert_ok(reed_adapter().init(event_queue()));

	Adapters a;
	a.ble = &g_ble;
	a.store = &g_store;
	a.led = &g_leds;
	a.power = &g_power;
	a.watchdog = &g_watchdog;
	static AppThread app(g_core, event_queue(), a);
	app.init();
	app.set_observer(observe);
	app.start();
	return nullptr;
}

} // namespace

ZTEST_SUITE(reed, nullptr, reed_setup, nullptr, nullptr, nullptr);

// Defined first on purpose: the core's crank count starts at 0 only for the first test.
// End to end: Boot, a subscribed CSC client, 100 clean revolutions at 80 rpm (750 ms each, the
// reed closed for 5 ms) through the real adapter and the real AppCore: the CSC notifications end
// with a cumulative crank count of 100.
ZTEST(reed, test_a_100_revolutions_at_80_rpm_reach_the_csc_notifications)
{
	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false},
								  StoredState{}))));
	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));
	k_sleep(K_MSEC(50));
	zassert_equal(g_core.state(), DeviceState::Idle);
	reset_seen();

	g_len = 0;
	for (int i = 0; i < 100; ++i) {
		add_pulse(kTicksPerSecond * 3 / 4 - ms(5), ms(5));
	}
	const std::uint32_t lost_before = event_queue().lost();
	run_script();
	k_sleep(K_SECONDS(3));  // the 1 Hz CSC notification after the last revolution

	zassert_equal(seen_count(), 200u);
	zassert_equal(event_queue().lost(), lost_before);
	zassert_equal(g_core.accepted_pulses(), 100u);
	zassert_true(g_ble.csc_count > 10u, "csc notifications: %u", g_ble.csc_count);
	zassert_equal(g_ble.crank_revs(), 100, "crank count in the last CSC notification");
}

// R9: 1000 pulses, 2000 edges, from 1-tick (30 us) contact-bounce spikes to a full 750 ms
// revolution, in an irregular order. Every edge arrives as an event, in order, once, with the
// timestamp taken inside the ISR.
ZTEST(reed, test_b_2000_edges_arrive_in_order_none_lost)
{
	static const std::uint32_t kDur[10] = {1, 2, 3, 7, ms(1), ms(2), ms(5), ms(10), ms(100), ms(750)};
	reset_seen();
	g_len = 0;
	for (int i = 0; i < 1000; ++i) {
		std::uint32_t gap = kDur[(i * 3 + 1) % 10];
		std::uint32_t closed = kDur[(i * 7) % 10];
		if (i % 50 < 10) {  // ten pulses in a row at bounce timescale: a bounce burst
			gap = 1 + i % 3;
			closed = 1 + i % 2;
		}
		add_pulse(gap, closed);
	}
	zassert_equal(g_len, 2000u);
	const std::uint32_t lost_before = event_queue().lost();
	run_script();

	zassert_equal(event_queue().lost(), lost_before, "events lost");
	zassert_equal(seen_count(), 2000u);
	std::uint64_t last = 0;
	for (std::size_t k = 0; k < 2000; ++k) {
		zassert_equal(g_seen[k].closed, k % 2 == 0, "edge %zu has the wrong level", k);
		zassert_true(g_seen[k].ticks > last, "edge %zu: time not increasing", k);
		last = g_seen[k].ticks;
		zassert_true(g_seen[k].ticks >= g_stamp[k].before && g_seen[k].ticks <= g_stamp[k].after,
			     "edge %zu: timestamp not taken in the ISR", k);
	}
}

// R2: the magnet rests on the reed. One closing edge, then nothing for a simulated hour: no
// event, no interrupt. Releasing it gives exactly one more edge.
ZTEST(reed, test_c_line_held_closed_for_an_hour_produces_no_events)
{
	reset_seen();
	g_len = 0;
	g_script[g_len++] = Step{ms(10), kLow};
	g_pos = 0;
	run_script();
	zassert_equal(seen_count(), 1u);
	zassert_true(g_seen[0].closed);

	const std::uint32_t lost_before = event_queue().lost();
	k_sleep(K_HOURS(1));
	zassert_equal(seen_count(), 1u, "events while the line was held: %zu", seen_count());
	zassert_equal(event_queue().lost(), lost_before);

	g_len = 0;
	g_script[g_len++] = Step{ms(10), kHigh};
	run_script();
	zassert_equal(seen_count(), 2u);
	zassert_false(g_seen[1].closed);
}

// R10: a burst of 100 edges inside one interrupt, faster than the app thread can drain (the
// queue holds CONFIG_XBIKE_EVENT_QUEUE_DEPTH). The ISR never blocks, the overflow is counted, what
// was accepted is the start of the burst in order, and the system goes on.
ZTEST(reed, test_d_burst_faster_than_the_queue_drains_is_counted)
{
	reset_seen();
	const std::uint32_t lost_before = event_queue().lost();
	k_timer_start(&g_burst_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_script_done, K_SECONDS(5)));
	k_sleep(K_MSEC(50));

	const std::uint32_t lost = event_queue().lost() - lost_before;
	// The queue holds `depth` events, plus the first one goes straight to the waiting app thread.
	zassert_true(lost >= static_cast<std::uint32_t>(kBurst - CONFIG_XBIKE_EVENT_QUEUE_DEPTH - 1),
		     "lost %u", lost);
	zassert_equal(seen_count() + lost, static_cast<std::size_t>(kBurst));
	for (std::size_t k = 0; k < seen_count(); ++k) {
		zassert_equal(g_seen[k].closed, k % 2 == 0, "accepted edge %zu out of order", k);
	}
	zassert_equal(event_queue().used(), 0u);

	// Still alive: a normal pulse after the burst goes through.
	reset_seen();
	const std::uint32_t lost_after = event_queue().lost();
	g_len = 0;
	add_pulse(ms(10), ms(5));
	run_script();
	zassert_equal(seen_count(), 2u);
	zassert_true(g_seen[0].closed);
	zassert_false(g_seen[1].closed);
	zassert_equal(event_queue().lost(), lost_after);
}
