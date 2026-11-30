// L2: the bench perf counters (src/perf_stats.cpp) on native_sim. The bench fake reed pedals
// (20 s idle, then 60 rpm and 90 rpm) through the real event queue, app thread and AppCore into a
// DisplayEngine whose fake panel takes 23 ms per frame (the bus time of a full frame at 400 kHz).
// The counters must then be sane: frames rendered and written, reed latency bounded, no lost
// events, the button-to-frame latency of one tap, and a parseable block.
// native_sim note: simulated time does not advance while code runs, so CPU timings (handle,
// render) read 0 here; only their counts are checked. Sleeps (the fake bus) do advance it.
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <cstdint>
#include <cstring>

#include <xbike/app_core.h>
#include <xbike/ticks.h>

#include "adapters/display/display_engine.h"
#include "adapters/reed.h"
#include "app_thread.h"
#include "event_queue.h"
#include "perf_stats.h"

using namespace xbike;
using namespace xbike::app;

namespace {

class NoBle final : public BleCycling {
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

class NoWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override {}
};

// A panel that takes the wire time of each write at 400 kHz (9 bit times per byte): a full frame,
// 1036 bytes, about 23 ms.
class SlowPanel final : public display::DisplayDevice {
 public:
	int start() override { return 0; }
	int write(const display::Region &r, const std::uint8_t *) override
	{
		const std::uint32_t bytes = display::write_bus_bytes(r.bytes());
		k_sleep(K_USEC(bytes * 9u * 1000u / 400u));
		bus_bytes += bytes;
		++writes;
		return 0;
	}
	int blanking_on() override { return 0; }
	int blanking_off() override { return 0; }
	int set_contrast(std::uint8_t) override { return 0; }
	volatile std::uint32_t writes = 0;
	volatile std::uint32_t bus_bytes = 0;
};

NoBle g_ble;
NoStore g_store;
NoLeds g_leds;
NoPower g_power;
NoWatchdog g_watchdog;
SlowPanel g_panel;
AppCore g_core;
K_THREAD_STACK_DEFINE(g_display_stack, 2048);

} // namespace

ZTEST_SUITE(perf_stats, nullptr, nullptr, nullptr, nullptr, nullptr);

ZTEST(perf_stats, test_counters_are_sane_after_a_bench_ride)
{
	static display::DisplayEngine engine(g_panel, g_display_stack, K_THREAD_STACK_SIZEOF(g_display_stack),
					     display::EngineConfig{255, 16, 5000, 3, 10});
	Adapters a;
	a.ble = &g_ble;
	a.store = &g_store;
	a.led = &g_leds;
	a.power = &g_power;
	a.watchdog = &g_watchdog;
	a.display = &engine;
	perf::init();
	engine.init();
	static AppThread app(g_core, event_queue(), a);
	app.init();
	app.start();
	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false},
								  StoredState{}))));
	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));
	k_sleep(K_MSEC(50));
	zassert_ok(reed_adapter().init(event_queue()));

	// 20 s idle, then 60 rpm; at 40 s one tap of "-" while the display is on.
	k_sleep(K_SECONDS(40));
	zassert_true(post_event(Event::of(now_ticks(), ButtonEdge{ButtonId::Down, true})));
	k_sleep(K_MSEC(100));
	zassert_true(post_event(Event::of(now_ticks(), ButtonEdge{ButtonId::Down, false})));
	// To 100 s: 60 rpm until 80 s, then 90 rpm.
	k_sleep(K_SECONDS(60));

	const perf::Snapshot s = perf::snapshot(false);
	const std::uint32_t reed_events = s.handle[static_cast<std::size_t>(EventType::ReedEdge)].n;
	zassert_true(reed_events >= 2 * 75, "reed edges handled: %u", reed_events);
	zassert_equal(s.reed_latency.n, reed_events);
	zassert_true(s.reed_latency.max_us < 5000, "reed latency max %u us", s.reed_latency.max_us);
	zassert_equal(s.lost_total, 0u);
	zassert_true(s.queue_hw >= 1 && s.queue_hw <= CONFIG_XBIKE_EVENT_QUEUE_DEPTH, "qhw %u", s.queue_hw);
	zassert_true(s.ticks_periodic >= 75 && s.ticks_periodic <= 81, "periodic ticks %u", s.ticks_periodic);
	zassert_true(s.events >= reed_events + s.ticks_periodic);
	zassert_true(s.commands > 0);

	// Frames: rendered once more for timing, identical to the core's; written by the display thread.
	zassert_true(s.frames >= 5, "frames %u", s.frames);
	zassert_equal(s.render.n, s.frames);
	zassert_equal(s.render_mismatch, 0u);
	zassert_true(s.display_write.n > 1 && s.display_write.n <= s.frames + 1);
	// Every frame sent is counted (the clear at start-up too), each in one device write here (the
	// engine's default cap is a whole frame); one may be on the bus right now. Since R4 a frame
	// identical to the panel is not sent but counted as skipped.
	zassert_true(g_panel.writes - s.display_write.n <= 1u, "writes %u, counted %u", g_panel.writes,
		     s.display_write.n);
	zassert_true(s.display_write.n + s.display_skipped <= s.frames + 1, "sent %u + skipped %u, frames %u",
		     s.display_write.n, s.display_skipped, s.frames);
	zassert_equal(s.display_full.n + s.display_partial, s.display_write.n, "full %u + partial %u",
		      s.display_full.n, s.display_partial);
	zassert_true(s.display_partial >= 1, "no partial frame");
	// The clear, and the first frame after the wake: whole panel, 1036 bytes, 23.3 ms of wire time.
	zassert_true(s.display_full.n >= 2 && s.display_full.min_us >= 22000, "full %u, min %u us",
		     s.display_full.n, s.display_full.min_us);
	zassert_equal(s.display_transactions, 2u * s.display_write.n);
	// Bytes as the panel saw them (partial writes since R4: fewer than a full frame each).
	zassert_true(g_panel.bus_bytes - s.display_bytes <= perf::kFullFrameBusBytes, "bytes %u, counted %u",
		     g_panel.bus_bytes, s.display_bytes);
	zassert_true(s.display_bytes < s.display_write.n * perf::kFullFrameBusBytes, "no partial write");
	// The clear at start-up is a full frame (23.3 ms of wire time); a rectangle takes less.
	zassert_true(s.display_write.min_us < 22000 && s.display_write.max_us >= 22000 &&
			     s.display_write.max_us < 30000,
		     "write time %u..%u us", s.display_write.min_us, s.display_write.max_us);
	// The same writes on the CPU clock: on native_sim that clock is the simulated time too.
	zassert_equal(s.display_write_cpu.n, s.display_write.n);
	// The hook measures itself (from its second call on).
	zassert_true(s.hook_ns.n > 0 && s.hook_ns.n < s.events);
	zassert_true(s.panel_on_ms > 70000, "panel on %u ms", s.panel_on_ms);  // on from the first pulse (20 s)
	zassert_true(s.panel_off_ms >= 15000, "panel off %u ms", s.panel_off_ms);

	// The tap: press edge -> its frame within the debounce + chord window (20 + 150 ms) and a tick.
	zassert_equal(s.button_to_frame.n, 1u);
	zassert_true(s.button_to_frame.max_us >= 20000 && s.button_to_frame.max_us < 300000,
		     "button to frame %u us", s.button_to_frame.max_us);

	zassert_true(s.stack_app_size > 0 && s.stack_app_used > 0 && s.stack_app_used < s.stack_app_size);
	zassert_true(s.stack_display_size == 2048 && s.stack_display_used > 0);

	// The block: every line starts with "perf: seq=<n>" and carries its keys.
	char line[400];
	const char *const must[perf::kLines] = {" v=2 ", " hook_ns=", " render=", " disp_skip="};
	for (int part = 0; part < perf::kLines; ++part) {
		const int n = perf::format_line(s, part, line, sizeof(line));
		zassert_true(n > 0 && static_cast<std::size_t>(n) < sizeof(line));
		zassert_equal(std::strncmp(line, "perf: seq=", 10), 0, "%s", line);
		zassert_not_null(std::strstr(line, must[part]), "%s", line);
		if (part == 3) {
			for (const char *key : {" disp_wr=", " disp_wr_cpu=", " disp_full=", " disp_part=", " disp_tx=",
						" disp_bytes=", " stk_disp="}) {
				zassert_not_null(std::strstr(line, key), "%s missing: %s", key, line);
			}
		}
	}
	// A line never runs past its buffer.
	char tiny[24];
	const int n = perf::format_line(s, 1, tiny, sizeof(tiny));
	zassert_true(n > 0 && n < static_cast<int>(sizeof(tiny)));
	zassert_equal(tiny[n], '\0');

	// Printing starts a new window.
	perf::print_block();
	const perf::Snapshot next = perf::snapshot(false);
	zassert_true(next.events < 20u, "a fresh window: %u events", next.events);
	zassert_equal(next.display_write.n + next.display_write_cpu.n, next.display_write.n * 2u);
	zassert_true(next.seq > s.seq);
}
