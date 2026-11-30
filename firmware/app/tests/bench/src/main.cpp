// L2: the bench fake reed (src/adapters/reed_fake.cpp) on native_sim with the real event queue,
// app thread and AppCore, and a stub BLE adapter. One full cycle of the script is 305 s of
// simulated time: 20 s idle | 60 s at 60 rpm | 60 s at 90 rpm | 15 s stop | 120 s at 80 rpm | 30 s idle,
// 60 + 90 + 160 = 310 pulses, one pulse per revolution (CONFIG_XBIKE_PULSES_PER_REV = 1).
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

constexpr std::uint32_t kScriptedRevolutions = 60 + 90 + 160;  // 310
constexpr std::uint64_t kSecond = kTicksPerSecond;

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

RecBle g_ble;
NoStore g_store;
NoLeds g_leds;
NoPower g_power;
NoWatchdog g_watchdog;
AppCore g_core;

constexpr std::size_t kMaxEdges = 700;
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

} // namespace

ZTEST_SUITE(bench_reed, nullptr, nullptr, nullptr, nullptr, nullptr);

// Defined first on purpose: the second test continues where this one ends.
ZTEST(bench_reed, test_a_one_cycle_of_the_script)
{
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

	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false},
								  StoredState{}))));
	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));
	k_sleep(K_MSEC(50));
	zassert_equal(g_core.state(), DeviceState::Idle);

	const std::uint64_t t0 = now_ticks();
	zassert_ok(reed_adapter().init(event_queue()));

	// 20 s idle: no pulse.
	k_sleep(K_SECONDS(19));
	zassert_equal(seen_count(), 0u);
	zassert_equal(g_core.state(), DeviceState::Idle);

	// 60 rpm from 20 s: two pulses (20 s, 21 s) make the device ACTIVE.
	k_sleep(K_MSEC(2500));  // t0 + 21.5 s
	zassert_equal(g_core.state(), DeviceState::Active);

	// The 90 rpm phase ends at 140 s; the stop lasts until 155 s.
	k_sleep(K_MSEC(118400));  // t0 + 139.9 s
	const std::uint32_t pulses_at_stop_start = g_core.accepted_pulses();
	zassert_equal(pulses_at_stop_start, 150u, "60 + 90 pulses before the stop");
	k_sleep(K_SECONDS(15));  // t0 + 154.9 s
	zassert_equal(g_core.accepted_pulses(), pulses_at_stop_start, "pulses during the stop");
	zassert_equal(g_core.crank().total_revolutions(), 150u);

	// The rest of the cycle: to the end of the 30 s idle (t0 + 305 s), plus a margin.
	k_sleep(K_MSEC(150600));  // t0 + 305.5 s
	k_sleep(K_SECONDS(3));                  // a CSC notification after the last revolution

	zassert_equal(event_queue().lost(), 0u);
	zassert_equal(seen_count(), 2u * kScriptedRevolutions);
	zassert_equal(g_core.accepted_pulses(), kScriptedRevolutions);
	zassert_equal(g_core.crank().total_revolutions(), kScriptedRevolutions, "scripted revolutions");
	zassert_equal(g_core.state(), DeviceState::Active, "back to IDLE needs 600 s of silence");
	zassert_equal(g_ble.cps_count, 0u, "ble_only never sends CPS");
	zassert_true(g_ble.csc_count > 100u);

	// The edges: alternate closed/open, 20 ms closed, exact periods, first close at 20 s.
	zassert_true(g_seen[0].closed);
	zassert_equal(g_seen[0].ticks, t0 + 20 * kSecond);
	for (std::size_t k = 0; k < seen_count(); ++k) {
		zassert_equal(g_seen[k].closed, k % 2 == 0, "edge %zu level", k);
		if (k % 2 == 1) {
			zassert_equal(g_seen[k].ticks - g_seen[k - 1].ticks, 655u, "closed time, edge %zu", k);
		}
	}
	zassert_equal(g_seen[2].ticks - g_seen[0].ticks, kSecond, "60 rpm period");
	// Pulse 60 is the first of the 90 rpm phase (80 s); pulse 61 follows one period later.
	zassert_equal(g_seen[120].ticks, t0 + 80 * kSecond);
	zassert_equal(g_seen[122].ticks - g_seen[120].ticks, 21845u, "90 rpm period (floor)");
	// Pulse 150 is the first after the stop: 155 s.
	zassert_equal(g_seen[300].ticks, t0 + 155 * kSecond);
	zassert_equal(g_seen[302].ticks - g_seen[300].ticks, 24576u, "80 rpm period");
	// The last pulse is the 160th of the 80 rpm phase: 155 s + 159 * 0.75 s.
	zassert_equal(g_seen[618].ticks, t0 + 155 * kSecond + 159 * 24576);
}

// The script repeats: after the 30 s closing idle and the 20 s opening idle the next cycle pulses.
ZTEST(bench_reed, test_b_the_script_repeats)
{
	const std::size_t before = seen_count();
	k_sleep(K_SECONDS(30));
	zassert_true(seen_count() > before, "no pulse of the second cycle");
	zassert_true(g_seen[before].closed);
}
