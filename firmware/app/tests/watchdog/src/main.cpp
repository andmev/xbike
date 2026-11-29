// L2: the watchdog adapter's logic on native_sim (FW2.8, docs/firmware-architecture.md 3.3, 5.7;
// edge cases S1, S3).
//
// native_sim has no nRF52 watchdog peripheral, so the real WatchdogCore (watchdog_core.cpp) runs
// against a fake chip behind WatchdogHal. The fake models what the hardware does: it counts down
// from the last feed and, when nothing fed it for the installed timeout, "resets" (records the
// time, which stands for the watchdog expiry). Virtual time is used (native_sim runs faster than
// real time), so minutes pass in milliseconds.
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

#include <cstdint>
#include <cstring>
#include <new>

#include "adapters/watchdog/watchdog_core.h"

LOG_MODULE_REGISTER(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

using namespace xbike;
using namespace xbike::app;
using namespace xbike::app::wdt;

namespace {

// ---- the fake chip --------------------------------------------------------------------------

struct Fake {
	// watchdog peripheral model
	std::uint32_t timeout_ms = 0;
	bool started = false;
	bool pre_running = false;  // left running by a soft reset
	std::int64_t last_feed_ms = 0;
	std::int64_t expired_at_ms = -1;
	int feeds = 0;
	int raw_feeds = 0;
	int install_rc = 0;
	int setup_rc = 0;
	// reset cause
	std::uint32_t cause = 0;
	int clears = 0;
	// reboot
	int reboots = 0;
	// retained RAM
	Retained retained{};
};
Fake g;
k_timer g_check_timer;

void check_expiry(k_timer *)
{
	if ((g.started || g.pre_running) && g.expired_at_ms < 0 &&
	    k_uptime_get() - g.last_feed_ms >= static_cast<std::int64_t>(g.timeout_ms)) {
		g.expired_at_ms = k_uptime_get();
	}
}

int f_install(std::uint32_t ms)
{
	if (g.install_rc == 0) {
		g.timeout_ms = ms;
	}
	return g.install_rc;
}
int f_setup()
{
	if (g.setup_rc == 0) {
		g.started = true;
		g.last_feed_ms = k_uptime_get();
	}
	return g.setup_rc;
}
void f_feed()
{
	++g.feeds;
	g.last_feed_ms = k_uptime_get();
}
bool f_running()
{
	return g.pre_running;
}
void f_feed_running()
{
	++g.raw_feeds;
	g.last_feed_ms = k_uptime_get();
}
std::uint32_t f_cause()
{
	return g.cause;
}
void f_clear()
{
	++g.clears;
}
void f_reboot()
{
	++g.reboots;
}
std::uint32_t f_uptime_s()
{
	return static_cast<std::uint32_t>(k_uptime_get() / 1000);
}

// A new boot of the same device: the retained RAM stays, everything else starts again. The kernel
// clock keeps running in the test, so "uptime" is taken relative to the boot's own start.
std::int64_t g_boot_start_ms;
std::uint32_t f_uptime_s_boot()
{
	return static_cast<std::uint32_t>((k_uptime_get() - g_boot_start_ms) / 1000);
}

WatchdogHal hal(bool boot_relative)
{
	WatchdogHal h{};
	h.install = f_install;
	h.setup = f_setup;
	h.feed = f_feed;
	h.running = f_running;
	h.feed_running = f_feed_running;
	h.reset_cause = f_cause;
	h.clear_reset_cause = f_clear;
	h.reboot = f_reboot;
	h.uptime_s = boot_relative ? f_uptime_s_boot : f_uptime_s;
	h.retained = &g.retained;
	return h;
}

void begin_boot(std::uint32_t cause)
{
	g.cause = cause;
	g_boot_start_ms = k_uptime_get();
}

// Cores live in a pool so that their tick work items can be cancelled between tests (a stale
// ticker would keep re-sealing the next test's RAM).
alignas(WatchdogCore) std::uint8_t g_pool_mem[24][sizeof(WatchdogCore)];
WatchdogCore *g_pool[24];
int g_pool_n;

WatchdogCore &make(bool boot_relative)
{
	zassert_true(g_pool_n < 24);
	g_pool[g_pool_n] = new (g_pool_mem[g_pool_n]) WatchdogCore(hal(boot_relative));
	return *g_pool[g_pool_n++];
}

void reset_world()
{
	for (int i = 0; i < g_pool_n; ++i) {
		g_pool[i]->cancel_ticker();
		g_pool[i]->~WatchdogCore();
	}
	g_pool_n = 0;
	k_timer_stop(&g_check_timer);
	const Retained keep = g.retained;
	(void)keep;
	g = Fake{};
	std::memset(&g.retained, 0xC3, sizeof(g.retained));  // power-on RAM is garbage
	g_boot_start_ms = k_uptime_get();
	k_timer_init(&g_check_timer, check_expiry, nullptr);
	k_timer_start(&g_check_timer, K_MSEC(100), K_MSEC(100));
}

void before(void *)
{
	reset_world();
}

} // namespace

ZTEST_SUITE(watchdog, nullptr, nullptr, before, nullptr, nullptr);

// ---- S1: a hung app thread resets the chip within 60 s ----------------------------------------

namespace {
K_SEM_DEFINE(g_stall, 0, 1);
volatile bool g_run_feeder;
WatchdogCore *g_feeder_core;
constexpr std::int64_t kFeedPeriodMs = 20000;  // CONFIG_XBIKE_WDT_FEED_INTERVAL_MS

K_THREAD_STACK_DEFINE(feeder_stack, 2048);
k_thread g_feeder_thread;

// Same shape as AppThread::run: wait for an event (here a plain sleep up to the feed interval),
// feed, repeat. When g_run_feeder drops the thread hangs, like a deadlocked app thread.
void feeder(void *, void *, void *)
{
	for (;;) {
		k_sleep(K_MSEC(kFeedPeriodMs));
		if (!g_run_feeder) {
			k_sem_take(&g_stall, K_FOREVER);  // hung
		}
		g_feeder_core->feed();
	}
}
} // namespace

ZTEST(watchdog, test_stalled_app_thread_expires_within_the_timeout)
{
	WatchdogCore &core = make(false);
	begin_boot(kCausePor);
	(void)core.reset_info();
	zassert_equal(core.start(), 0);
	zassert_equal(g.timeout_ms, 60000u, "the watchdog must be installed with 60 s");
	zassert_true(g.started);

	g_feeder_core = &core;
	g_run_feeder = true;
	k_thread_create(&g_feeder_thread, feeder_stack, K_THREAD_STACK_SIZEOF(feeder_stack), feeder,
			nullptr, nullptr, nullptr, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);

	// 10 minutes of a healthy thread: fed every 20 s, never expires.
	k_sleep(K_SECONDS(600));
	zassert_equal(g.expired_at_ms, -1, "a thread that feeds must keep the device alive");
	zassert_true(g.feeds >= 29, "fed %d times", g.feeds);

	// The thread hangs (no more feeds). The last feed happened at last_feed_ms.
	g_run_feeder = false;
	k_sleep(K_SECONDS(21));  // let it reach the hang
	const std::int64_t last = g.last_feed_ms;
	k_sleep(K_SECONDS(120));
	zassert_true(g.expired_at_ms >= 0, "a hung app thread must trip the watchdog");
	const std::int64_t after = g.expired_at_ms - last;
	zassert_true(after >= 60000 && after <= 60200,
		     "expiry %lld ms after the last feed, expected 60000", after);
	k_thread_abort(&g_feeder_thread);
}

ZTEST(watchdog, test_nothing_is_fed_before_start)
{
	WatchdogCore &core = make(false);
	begin_boot(kCausePor);
	(void)core.reset_info();
	core.feed();  // before start(): must not touch the peripheral
	zassert_equal(g.feeds, 0);
	k_sleep(K_SECONDS(100));
	zassert_equal(g.expired_at_ms, -1, "not started: no expiry");
}

ZTEST(watchdog, test_start_failure_is_reported_and_nothing_is_fed)
{
	WatchdogCore &core = make(false);
	g.install_rc = -ENODEV;
	begin_boot(kCausePor);
	(void)core.reset_info();
	zassert_equal(core.start(), -ENODEV);
	core.feed();
	zassert_equal(g.feeds, 0);
	g.install_rc = 0;
	g.setup_rc = -EINVAL;
	WatchdogCore &core2 = make(false);
	zassert_equal(core2.start(), -EINVAL);
}

ZTEST(watchdog, test_watchdog_left_running_by_a_soft_reset_is_reloaded_at_once)
{
	WatchdogCore &core = make(false);
	g.pre_running = true;
	g.started = false;
	begin_boot(kCauseSoftware);
	(void)core.reset_info();
	zassert_equal(g.raw_feeds, 1, "reset_info() must reload a running watchdog");
}

// ---- reset reason and previous uptime -------------------------------------------------------

ZTEST(watchdog, test_cold_boot_with_garbage_ram_gives_poweron_and_zeros)
{
	WatchdogCore &core = make(false);
	begin_boot(kCausePor);
	const ResetInfo r = core.reset_info();
	zassert_equal(r.reason, ResetReason::PowerOn);
	zassert_equal(r.previous_uptime_s, 0u);
	zassert_false(r.fault_valid);
	zassert_equal(g.clears, 1, "RESETREAS must be cleared");
	zassert_true(retained_valid(g.retained));
}

ZTEST(watchdog, test_previous_uptime_survives_a_warm_reset)
{
	// boot 1 (cold), runs 300 s with a feeder, then the watchdog resets the chip
	WatchdogCore &boot1 = make(true);
	begin_boot(kCausePor);
	(void)boot1.reset_info();
	zassert_equal(boot1.start(), 0);
	for (int i = 0; i < 15; ++i) {
		k_sleep(K_SECONDS(20));
		boot1.feed();
	}
	// boot 2: same retained RAM, hardware reports a watchdog reset
	WatchdogCore &boot2 = make(true);
	begin_boot(kCauseWatchdog);
	const ResetInfo r = boot2.reset_info();
	zassert_equal(r.reason, ResetReason::Watchdog);
	zassert_between_inclusive(r.previous_uptime_s, 295u, 300u);
	zassert_false(r.fault_valid);
}

ZTEST(watchdog, test_ram_is_discarded_after_poweron)
{
	WatchdogCore &boot1 = make(true);
	begin_boot(kCausePor);
	(void)boot1.reset_info();
	k_sleep(K_SECONDS(50));
	boot1.feed();
	WatchdogCore &boot2 = make(true);
	begin_boot(kCausePor);  // power removed in between: RAM would be lost on hardware
	const ResetInfo r = boot2.reset_info();
	zassert_equal(r.reason, ResetReason::PowerOn);
	zassert_equal(r.previous_uptime_s, 0u);
}

// ---- S3: the fatal path stores a fingerprint and reboots -----------------------------------

ZTEST(watchdog, test_fatal_error_stores_fingerprint_and_requests_reboot)
{
	WatchdogCore &boot1 = make(true);
	begin_boot(kCausePor);
	(void)boot1.reset_info();
	zassert_equal(boot1.start(), 0);
	k_sleep(K_SECONDS(42));
	boot1.feed();

	boot1.on_fatal(/*K_ERR_CPU_EXCEPTION*/ 0, 0x00027ABC, 0x00027DEF);
	zassert_equal(g.reboots, 1, "the fatal path must request a reboot");
	zassert_true(retained_valid(g.retained), "the record must be sealed");
	zassert_equal(g.retained.fault_valid, 1);
	zassert_equal(g.retained.fault_pc, 0x00027ABCu);
	zassert_equal(g.retained.fault_lr, 0x00027DEFu);

	// next boot: a software reset (sys_reboot) with a stored fingerprint is a Fault
	WatchdogCore &boot2 = make(true);
	begin_boot(kCauseSoftware);
	const ResetInfo r = boot2.reset_info();
	zassert_equal(r.reason, ResetReason::Fault);
	zassert_true(r.fault_valid);
	zassert_equal(r.fault_pc, 0x00027ABCu);
	zassert_equal(r.fault_lr, 0x00027DEFu);
	zassert_between_inclusive(r.previous_uptime_s, 41u, 43u);

	// consumed: a plain software reboot afterwards is not reported as a fault
	WatchdogCore &boot3 = make(true);
	begin_boot(kCauseSoftware);
	const ResetInfo r3 = boot3.reset_info();
	zassert_equal(r3.reason, ResetReason::Software);
	zassert_false(r3.fault_valid);
}

ZTEST(watchdog, test_fatal_error_before_any_boot_record_still_works)
{
	WatchdogCore &core = make(false);
	// retained RAM is garbage and reset_info() never ran
	core.on_fatal(4, 1, 2);
	zassert_equal(g.reboots, 1);
	zassert_true(retained_valid(g.retained));
	zassert_equal(g.retained.fault_valid, 1);
	zassert_equal(g.retained.fault_reason, 4u);
}

// ---- 5.5: the slow-RESET detection primitive ---------------------------------------------

ZTEST(watchdog, test_five_slow_pin_resets_are_counted_then_a_long_boot_clears)
{
	// Boot 0 is a cold start; then five RESET presses each 2..10 s after the previous boot.
	WatchdogCore &first = make(true);
	begin_boot(kCausePor);
	(void)first.reset_info();
	zassert_equal(first.consecutive_short_resets(), 0);
	k_sleep(K_SECONDS(5));

	WatchdogCore &c1 = make(true);
	WatchdogCore &c2 = make(true);
	WatchdogCore &c3 = make(true);
	WatchdogCore &c4 = make(true);
	WatchdogCore &c5 = make(true);
	WatchdogCore *chain[] = {&c1, &c2, &c3, &c4, &c5};
	for (int i = 0; i < 5; ++i) {
		begin_boot(kCausePin);
		(void)chain[i]->reset_info();
		zassert_equal(chain[i]->consecutive_short_resets(), i + 1, "press %d", i + 1);
		k_sleep(K_SECONDS(5));
	}

	// a boot that stays up 30 s, then RESET: not slow
	WatchdogCore &c6 = make(true);
	begin_boot(kCausePin);
	(void)c6.reset_info();
	zassert_equal(c6.consecutive_short_resets(), 6);
	k_sleep(K_SECONDS(30));
	WatchdogCore &c7 = make(true);
	begin_boot(kCausePin);
	(void)c7.reset_info();
	zassert_equal(c7.consecutive_short_resets(), 0, "a boot that lived 30 s clears the count");
}

ZTEST(watchdog, test_a_quick_double_press_and_other_resets_do_not_count)
{
	WatchdogCore &a = make(true);
	begin_boot(kCausePor);
	(void)a.reset_info();
	k_sleep(K_MSEC(900));  // quick press: the bootloader gesture
	WatchdogCore &b = make(true);
	begin_boot(kCausePin);
	(void)b.reset_info();
	zassert_equal(b.consecutive_short_resets(), 0);
	k_sleep(K_SECONDS(5));
	WatchdogCore &c = make(true);
	begin_boot(kCauseWatchdog);  // not a pin reset
	(void)c.reset_info();
	zassert_equal(c.consecutive_short_resets(), 0);
}
