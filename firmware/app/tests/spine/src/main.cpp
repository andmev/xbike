// L2: the app spine on native_sim (docs/firmware-architecture.md 3.3, 8.1).
//
// The real event queue, app thread and AppCore run with recording stub adapters. A k_timer stands
// in for the reed GPIO interrupt: its expiry function runs in ISR context, exactly like the reed
// adapter's handler will.
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <cstdint>

#include <xbike/app_core.h>
#include <xbike/ticks.h>

#include "app_thread.h"
#include "event_queue.h"

using namespace xbike;
using namespace xbike::app;

namespace {

// ---- recording adapters (called on the app thread) -------------------------------------------

constexpr std::size_t kCommandKinds = static_cast<std::size_t>(CommandType::SetBatteryStatus) + 1;
atomic_t g_commands[kCommandKinds];
atomic_t g_feeds;

void record(CommandType t)
{
	atomic_inc(&g_commands[static_cast<std::size_t>(t)]);
}

long commands(CommandType t)
{
	return atomic_get(&g_commands[static_cast<std::size_t>(t)]);
}

class RecBle final : public BleCycling {
 public:
	int init(EventQueue &) override { return 0; }
	void notify_csc(const NotifyCsc &) override { record(CommandType::NotifyCsc); }
	void notify_cps(const NotifyCps &) override { record(CommandType::NotifyCps); }
	void set_battery_level(std::uint8_t) override { record(CommandType::SetBatteryLevel); }
	void set_battery_status(const SetBatteryStatus &) override
	{
		record(CommandType::SetBatteryStatus);
	}
	void adv_start(std::uint16_t) override { record(CommandType::AdvStart); }
	void adv_stop() override { record(CommandType::AdvStop); }
	void disconnect_all() override { record(CommandType::DisconnectAll); }
};

class RecStore final : public Store {
 public:
	StoredState load() override { return StoredState{}; }
	void persist_level(const PersistLevel &) override { record(CommandType::PersistLevel); }
	void persist_crash_loop(const PersistCrashLoop &) override
	{
		record(CommandType::PersistCrashLoop);
	}
	void journal_persist(const JournalPersist &) override { record(CommandType::JournalPersist); }
};

class RecLeds final : public Leds {
 public:
	int init() override { return 0; }
	void set(LedPattern) override { record(CommandType::Led); }
};

class RecPower final : public Power {
 public:
	void init_early() override {}
	BootPower measure_boot() override { return BootPower{3900, false, false}; }
	int init(EventQueue &) override { return 0; }
	void sample_battery() override { record(CommandType::SampleBattery); }
	void enter_low_battery() override { record(CommandType::EnterLowBattery); }
};

class RecWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override { atomic_inc(&g_feeds); }
};

class RecDisplay final : public Display {
 public:
	int init() override { return 0; }
	void write_frame(const Framebuffer &frame) override
	{
		last = frame;  // copied during the call, as the real adapter must
		record(CommandType::DisplayFrame);
	}
	bool wait_idle(std::int32_t) override { return true; }
	void set_power(UiBrightness level) override
	{
		power = level;
		record(CommandType::DisplayPower);
	}
	Framebuffer last{};
	UiBrightness power = UiBrightness::Off;
};

RecBle g_ble;
RecDisplay g_display;
RecStore g_store;
RecLeds g_leds;
RecPower g_power;
RecWatchdog g_watchdog;
AppCore g_core;

// ---- events as the app thread saw them (observer runs on the app thread) ---------------------

constexpr std::size_t kMaxSeen = 512;
struct Seen {
	EventType type;
	std::uint64_t ticks;
	bool closed;
};
Seen g_seen[kMaxSeen];
atomic_t g_seen_count;

void observe(const Event &e)
{
	const auto i = static_cast<std::size_t>(atomic_get(&g_seen_count));
	if (i < kMaxSeen) {
		g_seen[i] = Seen{e.type, e.ticks, e.type == EventType::ReedEdge && e.reed.closed};
		atomic_inc(&g_seen_count);
	}
}

AppThread *g_app;

void *spine_setup(void)
{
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
	g_app = &app;
	return nullptr;
}

// ---- the fake reed ISR ----------------------------------------------------------------------

constexpr int kEdges = 100;
std::uint64_t g_posted_ticks[kEdges];
bool g_post_ok[kEdges];
bool g_in_isr[kEdges];
int g_edge;
K_SEM_DEFINE(g_edges_done, 0, 1);

void reed_isr(k_timer *timer)
{
	const int i = g_edge++;
	g_in_isr[i] = k_is_in_isr();
	g_posted_ticks[i] = now_ticks();
	g_post_ok[i] = post_event_from_isr(Event::of(g_posted_ticks[i], ReedEdge{i % 2 == 0}));
	if (g_edge == kEdges) {
		k_timer_stop(timer);
		k_sem_give(&g_edges_done);
	}
}
K_TIMER_DEFINE(g_reed_timer, reed_isr, nullptr);

} // namespace

ZTEST_SUITE(spine, nullptr, spine_setup, nullptr, nullptr, nullptr);

// Kernel ticks are the core's unit: one second of uptime = 32768 ticks.
ZTEST(spine, test_now_ticks_is_32768_per_second)
{
	const std::uint64_t t0 = now_ticks();
	k_sleep(K_SECONDS(1));
	const std::uint64_t dt = now_ticks() - t0;
	zassert_true(dt >= kTicksPerSecond && dt <= kTicksPerSecond + 2, "dt = %llu",
		     static_cast<unsigned long long>(dt));
}

// Boot, then a ride: 100 reed edges (50 revolutions at 120 rpm) posted from ISR context. Every
// edge reaches the app thread, in order, with its own timestamp; the core goes ACTIVE and the
// timer-driven Ticks produce CSC notifications.
ZTEST(spine, test_boot_and_100_edges_from_isr)
{
	const std::uint32_t lost_before = event_queue().lost();
	const auto seen_before = static_cast<std::size_t>(atomic_get(&g_seen_count));

	// A boot after a fault with corrupt stored settings: both show up in the journal (end to end
	// through make_boot), and they are persisted as ordinary journal records.
	StoredState stored{};
	stored.flags = kStoreCorrupt | kStoreMountFailed;
	Event boot = Event::of(now_ticks(),
			       make_boot(ResetInfo{ResetReason::Fault, 5, true, 0x00012345u, 0xFFFFFFF9u, 4},
					 BootPower{3900, false, false}, stored));
	zassert_true(event_queue().post(boot));
	k_sleep(K_MSEC(10));
	zassert_equal(g_core.state(), DeviceState::Idle);
	{
		const Journal &j = g_core.journal();
		JournalArgs args[kCrashFingerprintRecords] = {};
		std::size_t crash_seen = 0;
		std::uint8_t settings_flags = 0;
		for (std::size_t i = 0; i < j.size(); ++i) {
			const JournalRecord r = j.at(i);
			if (r.type == static_cast<std::uint8_t>(JournalType::SettingsProblem)) {
				settings_flags = r.arg8;
			} else if (r.type >= static_cast<std::uint8_t>(JournalType::CrashPc) &&
				   r.type <= static_cast<std::uint8_t>(JournalType::CrashFaultHigh)) {
				args[r.type - static_cast<std::uint8_t>(JournalType::CrashPc)] =
					JournalArgs{r.arg8, r.arg16};
				++crash_seen;
			}
		}
		zassert_equal(settings_flags, kStoreCorrupt | kStoreMountFailed);
		zassert_equal(crash_seen, 3u);
		const CrashFingerprint f = unpack_crash_fingerprint(args);
		zassert_equal(f.pc, 0x00012345u);
		zassert_equal(f.lr, 0xFFFFFFF9u);
		zassert_equal(f.reason, 4u);
	}
	zassert_equal(commands(CommandType::SetBatteryLevel), 1);
	zassert_equal(commands(CommandType::SetBatteryStatus), 1);  // R7: once at boot
	zassert_equal(commands(CommandType::Led), 1);  // BootFlash

	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));

	k_timer_start(&g_reed_timer, K_MSEC(250), K_MSEC(250));
	zassert_ok(k_sem_take(&g_edges_done, K_SECONDS(60)));
	k_sleep(K_SECONDS(2));  // let the app thread drain and a few more Ticks pass

	zassert_equal(event_queue().lost(), lost_before, "events lost");
	for (int i = 0; i < kEdges; ++i) {
		zassert_true(g_in_isr[i], "edge %d not posted from an ISR", i);
		zassert_true(g_post_ok[i], "edge %d rejected", i);
	}

	// Every edge arrived once, in posting order, with the timestamp taken in the ISR.
	const auto seen_end = static_cast<std::size_t>(atomic_get(&g_seen_count));
	zassert_true(seen_end < kMaxSeen, "observer buffer full");
	int edge = 0;
	std::uint64_t last = 0;
	for (std::size_t i = seen_before; i < seen_end; ++i) {
		zassert_true(g_seen[i].ticks >= last, "time went backwards at event %zu", i);
		last = g_seen[i].ticks;
		if (g_seen[i].type != EventType::ReedEdge) {
			continue;
		}
		zassert_true(edge < kEdges, "more edges than posted");
		zassert_equal(g_seen[i].ticks, g_posted_ticks[edge], "edge %d out of order", edge);
		zassert_equal(g_seen[i].closed, edge % 2 == 0, "edge %d payload", edge);
		if (edge > 0) {
			zassert_true(g_posted_ticks[edge] > g_posted_ticks[edge - 1]);
		}
		++edge;
	}
	zassert_equal(edge, kEdges, "edges seen: %d", edge);

	// The core rode with them: ACTIVE, advertising, 1 Hz CSC notifications from the k_timer.
	zassert_equal(g_core.accepted_pulses(), kEdges / 2);
	zassert_equal(g_core.state(), DeviceState::Active);
	zassert_true(commands(CommandType::AdvStart) >= 1);
	zassert_true(commands(CommandType::NotifyCsc) >= 20, "NotifyCsc %ld",
		     commands(CommandType::NotifyCsc));
	zassert_true(atomic_get(&g_feeds) >= static_cast<long>(seen_end - seen_before),
		     "watchdog not fed after every event");
	zassert_equal(g_app->command_overflows(), 0u);

	// Pedalling woke the display (dimmed, 3.4.1): it was switched on and given the core's frame.
	zassert_equal(g_display.power, UiBrightness::Dim);
	zassert_true(commands(CommandType::DisplayFrame) >= 1);
	zassert_true(g_display.last == g_core.framebuffer(), "the frame differs from the core's");
	zassert_equal(commands(CommandType::EnterBootloader), 0);
}

// A deliberately tiny queue: producers never block, the overflow is counted, and what got in is
// intact and in order.
namespace {
XBIKE_EVENT_MSGQ_DEFINE(g_tiny_msgq, 2);
EventQueue g_tiny(&g_tiny_msgq);
int g_tiny_accepted;
K_SEM_DEFINE(g_tiny_done, 0, 1);

void tiny_isr(k_timer *)
{
	for (int i = 0; i < 10; ++i) {
		if (g_tiny.post_from_isr(Event::of(static_cast<std::uint64_t>(100 + i), ReedEdge{true}))) {
			++g_tiny_accepted;
		}
	}
	k_sem_give(&g_tiny_done);
}
K_TIMER_DEFINE(g_tiny_timer, tiny_isr, nullptr);
} // namespace

ZTEST(spine, test_tiny_queue_counts_losses_without_blocking)
{
	k_timer_start(&g_tiny_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&g_tiny_done, K_SECONDS(1)));
	zassert_equal(g_tiny_accepted, 2);
	zassert_equal(g_tiny.lost(), 8u);
	zassert_equal(g_tiny.used(), 2u);

	// Thread context: also returns at once, also counted.
	const std::int64_t t0 = k_uptime_ticks();
	zassert_false(g_tiny.post(Event::of(200, ReedEdge{false})));
	zassert_equal(k_uptime_ticks(), t0, "post blocked");
	zassert_equal(g_tiny.lost(), 9u);

	Event e;
	zassert_true(g_tiny.take(e, K_NO_WAIT));
	zassert_equal(e.ticks, 100u);
	zassert_true(g_tiny.take(e, K_NO_WAIT));
	zassert_equal(e.ticks, 101u);
	zassert_false(g_tiny.take(e, K_NO_WAIT));
}

// R6: the queue holds 16-byte entries; a Boot's payload waits in one side slot. It comes out whole,
// a second Boot while the first waits is dropped and counted, and the slot is free again after the
// take.
namespace {
XBIKE_EVENT_MSGQ_DEFINE(g_boot_msgq, 4);
EventQueue g_boot_q(&g_boot_msgq);
} // namespace

ZTEST(spine, test_boot_payload_through_the_compact_queue)
{
	Boot b{};
	b.reset_reason = ResetReason::Fault;
	b.previous_uptime_s = 123456;
	b.battery_mv = 3777;
	b.fault_valid = true;
	b.fault_pc = 0x00012345u;
	b.crash_count = 3;
	b.crash_uptimes[2] = 99;
	zassert_true(g_boot_q.post(Event::of(42, b)));
	zassert_true(g_boot_q.post(Event::of(43, ReedEdge{true})));
	zassert_false(g_boot_q.post(Event::of(44, b)), "a second Boot while the slot is taken");
	zassert_equal(g_boot_q.lost(), 1u);

	Event e;
	zassert_true(g_boot_q.take(e, K_NO_WAIT));
	zassert_equal(e.type, EventType::Boot);
	zassert_equal(e.ticks, 42u);
	zassert_equal(e.boot.reset_reason, ResetReason::Fault);
	zassert_equal(e.boot.previous_uptime_s, 123456u);
	zassert_equal(e.boot.battery_mv, 3777);
	zassert_true(e.boot.fault_valid);
	zassert_equal(e.boot.fault_pc, 0x00012345u);
	zassert_equal(e.boot.crash_count, 3);
	zassert_equal(e.boot.crash_uptimes[2], 99u);
	zassert_true(g_boot_q.take(e, K_NO_WAIT));
	zassert_equal(e.type, EventType::ReedEdge);
	zassert_true(e.reed.closed);
	zassert_equal(e.ticks, 43u);

	zassert_true(g_boot_q.post(Event::of(45, b)), "the slot is free after the take");
	zassert_true(g_boot_q.take(e, K_NO_WAIT));
	zassert_equal(e.boot.battery_mv, 3777);
	zassert_false(g_boot_q.take(e, K_NO_WAIT));
}
