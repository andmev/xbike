// L2: the display adapter on native_sim (FW3.6; docs/firmware-architecture.md 3.3, 5.4, family D).
//
// native_sim has no SSD1306, so the real DisplayEngine (mailbox, display thread, power order,
// back-off) runs against a fake DisplayDevice that records every call, can fail it and can make it
// take bus time. One test runs the real ZephyrPanel against Zephyr's dummy display, and one rides
// through the real app thread and AppCore while every display call fails on a stuck bus.
#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <new>

#include <xbike/app_core.h>
#include <xbike/screen_render.h>
#include <xbike/ticks.h>

#include "adapters/display/display_engine.h"
#include "adapters/display/display_stats.h"
#include "adapters/display/zephyr_panel.h"
#include "app_thread.h"
#include "event_queue.h"

using namespace xbike;
using namespace xbike::app;
using namespace xbike::app::display;

namespace {

// ---- the fake panel ---------------------------------------------------------------------------

enum class Op : std::uint8_t { Start, Write, BlankOn, BlankOff, Contrast };

struct Call {
	Op op;
	std::uint8_t arg;  // contrast value
	std::int64_t ms;   // k_uptime_get() when the call began
	int rc;
	Region region;     // Write only
};

constexpr int kMaxCalls = 256;
constexpr int kKeptFrames = 4;

// Called on the display thread only. The test reads the log after wait_idle() or a sleep.
class FakeDevice final : public DisplayDevice {
 public:
	int start() override
	{
		int rc = start_rc;
		if (start_fail_next > 0) {  // a panel that NAKs (or is absent) for n attempts
			--start_fail_next;
			rc = -EIO;
		}
		return record(Op::Start, 0, rc);
	}
	// The panel RAM is modelled: a successful write lands in ram; any failed call (power ones
	// too) scribbles over the WHOLE RAM (a glitch may land anywhere, a command byte taken as
	// data may move the address window): nothing the panel showed may be trusted afterwards.
	int write(const Region &r, const std::uint8_t *data) override
	{
		region_ = r;
		if (!r.valid() || r.bytes() > max_bytes) {  // the board: -EINVAL, or -ENOSPC (TWIM)
			return record(Op::Write, 0, -ENOSPC);
		}
		const int rc = record(Op::Write, 0, next_rc());
		if (rc == 0) {
			for (int p = 0; p < r.pages; ++p) {
				for (int c = 0; c < r.cols; ++c) {
					const std::size_t at = static_cast<std::size_t>(
						(r.page0 + p) * kDisplayWidth + r.col0 + c);
					ram.bytes[at] = data[p * r.cols + c];
				}
			}
		}
		if (rc == 0) {
			frames[written % kKeptFrames] = ram;
			++written;
		}
		return rc;
	}
	int blanking_on() override { return record(Op::BlankOn, 0, next_rc()); }
	int blanking_off() override { return record(Op::BlankOff, 0, next_rc()); }
	int set_contrast(std::uint8_t c) override { return record(Op::Contrast, c, next_rc()); }
	void recover() override { atomic_inc(&recovers); }
	void idle() override
	{
		atomic_inc(&idles);
		suspended = true;
	}

	int count() const { return static_cast<int>(atomic_get(&ncalls)); }
	const PageFrame &last_frame() const { return frames[(written - 1) % kKeptFrames]; }

	int start_rc = 0;
	int start_fail_next = 0;    // the next n start() calls fail with -EIO
	int fail_rc = 0;            // every call but start() fails with this
	int fail_next = 0;          // the next n calls fail with -EIO
	int fail_at = 0;            // the n-th call from now (1 = the next) fails with -EIO
	std::uint32_t fail_permille = 0;  // each call fails with this probability (deterministic)
	std::uint32_t fail_seed = 1;
	int injected = 0;           // failures injected so far
	std::int32_t bus_ms = 0;    // bus time per call: the thread blocks (the TWIM DMA wait)
	std::uint32_t cpu_us = 0;   // CPU time per call (busy)
	std::size_t max_bytes = kFramebufferBytes;  // larger writes fail like an overfull TWIM buffer
	Call calls[kMaxCalls] = {};
	atomic_t ncalls = ATOMIC_INIT(0);
	atomic_t recovers = ATOMIC_INIT(0);
	atomic_t idles = ATOMIC_INIT(0);
	bool suspended = false;  // idle() since the last call
	PageFrame frames[kKeptFrames] = {};  // the panel RAM after each successful write
	int written = 0;
	PageFrame ram = {};

 private:
	Region region_{};
	int next_rc()
	{
		int rc = fail_rc;
		if (fail_next > 0) {
			--fail_next;
			rc = -EIO;
		}
		if (fail_at > 0 && --fail_at == 0) {
			rc = -EIO;
		}
		if (fail_permille != 0) {
			fail_seed = fail_seed * 1664525u + 1013904223u;
			if ((fail_seed >> 8) % 1000u < fail_permille) {
				rc = -EIO;
			}
		}
		if (rc != 0) {
			++injected;
			for (std::size_t i = 0; i < sizeof(ram.bytes); ++i) {
				ram.bytes[i] = static_cast<std::uint8_t>(0xA5u ^ (i * 31u) ^ static_cast<unsigned>(injected));
			}
		}
		return rc;
	}
	int record(Op op, std::uint8_t arg, int rc)
	{
		suspended = false;  // every call wakes the bus
		const int i = count();
		if (i < kMaxCalls) {
			calls[i] = Call{op, arg, k_uptime_get(), rc, op == Op::Write ? region_ : Region{}};
		}
		atomic_inc(&ncalls);
		if (cpu_us != 0) {
			k_busy_wait(cpu_us);
		}
		if (bus_ms != 0) {
			k_sleep(K_MSEC(bus_ms));
		}
		return rc;
	}
};

// ---- engines: one display thread each, never stopped ------------------------------------------

constexpr std::uint8_t kFull = 200;
constexpr std::uint8_t kDim = 20;
constexpr std::int64_t kBackoffMs = CONFIG_XBIKE_DISPLAY_BACKOFF_MS;
constexpr EngineConfig kConfig{kFull, kDim, CONFIG_XBIKE_DISPLAY_BACKOFF_MS,
			       CONFIG_XBIKE_DISPLAY_ERRORS_BEFORE_BACKOFF,
			       CONFIG_XBIKE_DISPLAY_THREAD_PRIORITY,
			       CONFIG_XBIKE_DISPLAY_FULL_REFRESH_S * 1000u,
			       CONFIG_XBIKE_DISPLAY_PROMOTE_PERMILLE};

constexpr int kEngines = 40;
K_THREAD_STACK_ARRAY_DEFINE(g_stacks, kEngines, 4096);
alignas(DisplayEngine) unsigned char g_engine_mem[kEngines][sizeof(DisplayEngine)];
int g_engines;

DisplayEngine &make_engine(DisplayDevice &device, const EngineConfig &config = kConfig)
{
	zassert_true(g_engines < kEngines, "raise kEngines");
	const int i = g_engines++;
	return *new (g_engine_mem[i])
		DisplayEngine(device, g_stacks[i], K_THREAD_STACK_SIZEOF(g_stacks[i]), config);
}

// Started and settled: Start, BlankOn, Write(clear). Returns the call count after that.
int ready(DisplayEngine &e, FakeDevice &dev)
{
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000), "never idle after init");
	zassert_equal(dev.count(), 3);
	return dev.count();
}

void expect_ops(const FakeDevice &dev, int from, std::initializer_list<Op> ops)
{
	zassert_equal(dev.count() - from, static_cast<int>(ops.size()), "calls: %d, expected %zu",
		      dev.count() - from, ops.size());
	int i = from;
	for (Op op : ops) {
		zassert_equal(dev.calls[i].op, op, "call %d is op %u, expected %u", i,
			      static_cast<unsigned>(dev.calls[i].op), static_cast<unsigned>(op));
		++i;
	}
}

// ---- frames ------------------------------------------------------------------------------------

// A different picture per seed, with the top-left and bottom-right pixels always lit and the
// top-right always dark.
Framebuffer pattern(std::uint32_t seed)
{
	Framebuffer f{};
	std::uint32_t s = seed * 2654435761u + 1u;
	for (auto &b : f) {
		s = s * 1664525u + 1013904223u;
		b = static_cast<std::uint8_t>(s >> 24);
	}
	f[0] |= 0x80;                      // (0, 0)
	f[kFramebufferBytes - 1] |= 0x01;  // (127, 63)
	f[15] &= 0xFE;                     // (127, 0)
	return f;
}

PageFrame pages_of(const Framebuffer &f)
{
	PageFrame p;
	to_pages(f, p);
	return p;
}

bool same(const PageFrame &a, const PageFrame &b)
{
	return std::memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0;
}

Framebuffer g_frames[3];

} // namespace

ZTEST_SUITE(display, nullptr, nullptr, nullptr, nullptr, nullptr);

// D22: the panel is brought up asleep with its RAM cleared before any request is taken.
ZTEST(display, test_init_leaves_the_panel_asleep_and_cleared)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	zassert_false(e.wait_idle(10), "idle before init");
	e.set_power(UiBrightness::Dim);  // queued before init: applied only after the panel is up
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, 0, {Op::Start, Op::BlankOn, Op::Write, Op::Contrast, Op::BlankOff});
	for (std::uint8_t b : dev.frames[0].bytes) {
		zassert_equal(b, 0);
	}
	const DisplayStats s = e.stats();
	zassert_equal(s.frames_written, 0u);  // the clear is not a frame
	zassert_equal(s.errors, 0u);
	zassert_false(s.disabled);
	zassert_true(atomic_get(&dev.idles) >= 1, "the bus was never let go");
}

// Frames reach the device byte-exact after conversion; a wake applies the contrast, then
// unblanks, then writes the frame; Full only changes the contrast; Off blanks.
ZTEST(display, test_frames_arrive_byte_exact_after_a_wake)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	int n = ready(e, dev);

	g_frames[0] = pattern(1);
	e.set_power(UiBrightness::Dim);
	e.write_frame(g_frames[0]);
	g_frames[0][0] = 0;  // the adapter copied the frame during the call
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Contrast, Op::BlankOff, Op::Write});
	zassert_equal(dev.calls[n].arg, kDim);
	zassert_true(same(dev.last_frame(), pages_of(pattern(1))), "frame differs");
	zassert_equal(dev.last_frame().bytes[0] & 0x01, 0x01, "(0, 0) not lit");
	zassert_equal(dev.last_frame().bytes[1023] & 0x80, 0x80, "(127, 63) not lit");
	zassert_equal(dev.last_frame().bytes[127] & 0x01, 0x00, "(127, 0) lit");

	n = dev.count();
	e.set_power(UiBrightness::Full);
	e.write_frame(pattern(2));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Contrast, Op::Write});
	zassert_equal(dev.calls[n].arg, kFull);
	zassert_true(same(dev.last_frame(), pages_of(pattern(2))));

	n = dev.count();
	e.set_power(UiBrightness::Off);
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::BlankOn});

	const DisplayStats s = e.stats();
	zassert_equal(s.frames_written, 2u);
	zassert_equal(s.frames_dropped, 0u);
	zassert_equal(s.errors, 0u);
}

// D5, D8, D18: 100 frames while a slow write is on the bus. Every call returns at once; only the
// frame on the bus and the newest one are written; the 99 in between are counted as dropped.
ZTEST(display, test_the_newest_of_a_burst_of_100_frames_wins)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));
	const int writes_before = dev.written;
	dev.bus_ms = 25;  // about one full frame at 400 kHz

	e.write_frame(pattern(100));
	k_sleep(K_MSEC(5));  // the display thread is now on the bus with frame 100
	const std::int64_t t0 = k_uptime_ticks();
	for (std::uint32_t i = 101; i <= 200; ++i) {
		e.write_frame(pattern(i));
	}
	zassert_equal(k_uptime_ticks(), t0, "write_frame waited");
	zassert_true(e.wait_idle(1000));

	zassert_equal(dev.written - writes_before, 2);
	zassert_true(same(dev.frames[(dev.written - 2) % kKeptFrames], pages_of(pattern(100))));
	zassert_true(same(dev.last_frame(), pages_of(pattern(200))), "not the newest frame");
	zassert_equal(e.stats().frames_dropped, 99u);
	zassert_equal(e.stats().frames_written, 2u);
}

// Order of power and frames: a frame queued before Off is never written after the blank (the one
// already on the bus finishes first); after a wake the frame is written after the unblank.
ZTEST(display, test_power_and_frames_keep_their_order)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));
	dev.bus_ms = 25;

	int n = dev.count();
	e.write_frame(pattern(1));
	k_sleep(K_MSEC(5));        // frame 1 is on the bus
	e.write_frame(pattern(2));  // queued ...
	e.set_power(UiBrightness::Off);  // ... and discarded
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Write, Op::BlankOn});
	zassert_true(same(dev.last_frame(), pages_of(pattern(1))));
	zassert_equal(e.stats().frames_dropped, 1u);

	// Asleep: the wake and its frame arrive together.
	dev.bus_ms = 0;
	n = dev.count();
	e.set_power(UiBrightness::Full);
	e.write_frame(pattern(3));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Contrast, Op::BlankOff, Op::Write});
	zassert_true(same(dev.last_frame(), pages_of(pattern(3))));

	// Off and back on before the thread ran: the panel ends lit and the new frame is written.
	n = dev.count();
	e.write_frame(pattern(4));
	e.set_power(UiBrightness::Off);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(5));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Contrast, Op::Write});
	zassert_equal(dev.calls[n].arg, kDim);
	zassert_true(same(dev.last_frame(), pages_of(pattern(5))));
	zassert_equal(e.stats().frames_dropped, 2u);
}

// D2: one failed write drops that frame; the next frame is written normally, no pause.
ZTEST(display, test_one_failed_write_drops_only_that_frame)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));

	dev.fail_next = 1;
	e.write_frame(pattern(1));
	k_sleep(K_MSEC(50));  // failed; the thread now waits to repair the panel (not idle)
	e.write_frame(pattern(2));
	zassert_true(e.wait_idle(1000));

	const DisplayStats s = e.stats();
	zassert_equal(s.errors, 1u);
	zassert_equal(s.frames_dropped, 1u);
	zassert_equal(s.frames_written, 1u);
	zassert_equal(s.backoffs, 0u);
	zassert_true(same(dev.last_frame(), pages_of(pattern(2))));
}

// R4: a frame identical to what the panel shows produces no bus traffic at all; a changed one does.
ZTEST(display, test_identical_frames_produce_no_bus_traffic)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(1));
	zassert_true(e.wait_idle(1000));
	const int n = dev.count();
	for (int i = 0; i < 10; ++i) {
		e.write_frame(pattern(1));
		zassert_true(e.wait_idle(1000));
	}
	zassert_equal(dev.count(), n, "an identical frame reached the bus");
	zassert_equal(e.stats().frames_skipped, 10u);
	zassert_equal(e.stats().frames_written, 1u);
	e.write_frame(pattern(2));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Write});
	zassert_true(same(dev.ram, pages_of(pattern(2))));
}

// R4: the first frame after the panel was off is always written over the whole panel, even when it
// is the picture the panel showed before it was blanked (no reset pin: the safe choice).
ZTEST(display, test_a_wake_rewrites_the_whole_panel)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(1));
	zassert_true(e.wait_idle(1000));
	e.set_power(UiBrightness::Off);
	zassert_true(e.wait_idle(1000));
	const int n = dev.count();
	e.set_power(UiBrightness::Full);
	e.write_frame(pattern(1));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Contrast, Op::BlankOff, Op::Write});
	zassert_true(dev.calls[n + 2].region == kWholePanel);
	zassert_true(same(dev.ram, pages_of(pattern(1))));
	zassert_equal(e.stats().frames_skipped, 0u);
}

// R4: a failed write leaves the panel unknown; the same frame sent again is written, not skipped.
ZTEST(display, test_a_failed_write_is_never_followed_by_a_skip)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 1;
	e.write_frame(pattern(1));
	k_sleep(K_MSEC(50));
	zassert_false(same(dev.ram, pages_of(pattern(1))), "the fake did not garble the region");
	const int n = dev.count();
	e.write_frame(pattern(1));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, n, {Op::Write});
	zassert_true(dev.calls[n].region == kWholePanel);
	zassert_true(same(dev.ram, pages_of(pattern(1))));
	zassert_equal(e.stats().frames_skipped, 0u);
}

// ---- partial updates (R4) ----------------------------------------------------------------------

namespace {

// The ride screen as the core draws it.
Framebuffer ride_frame(std::uint16_t rpm, std::uint16_t watts, std::uint8_t shift = 0)
{
	UiView v;
	v.screen = UiScreen::Ride;
	v.brightness = UiBrightness::Dim;
	v.level = 8;
	v.cadence_rpm = rpm;
	v.power_w = watts;
	v.power_valid = true;
	v.battery_percent = 76;
	v.ble_connected = true;
	v.shift_x = shift;
	v.shift_y = shift;
	Framebuffer f{};
	render(v, f);
	return f;
}

} // namespace

// A ride-like sequence (cadence and power change every second): after the first frame, which
// rewrites the whole panel after the wake, only rectangles go on the bus, each far smaller than a
// frame, and after every frame the panel RAM rebuilt from the recorded writes equals that frame.
ZTEST(display, test_a_ride_writes_only_rectangles_after_the_first_frame)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	g_frames[0] = ride_frame(80, 150);
	e.write_frame(g_frames[0]);
	zassert_true(e.wait_idle(1000));
	zassert_equal(dev.calls[dev.count() - 1].op, Op::Write);
	zassert_true(dev.calls[dev.count() - 1].region == kWholePanel);
	std::size_t bytes = 0;
	for (std::uint16_t i = 1; i <= 40; ++i) {
		const int n = dev.count();
		g_frames[0] = ride_frame(static_cast<std::uint16_t>(80 + i % 17), static_cast<std::uint16_t>(150 + 3 * i));
		e.write_frame(g_frames[0]);
		zassert_true(e.wait_idle(1000));
		zassert_true(same(dev.ram, pages_of(g_frames[0])), "panel differs after frame %u", i);
		zassert_equal(dev.count(), n + 1, "frame %u: %d calls", i, dev.count() - n);
		const Region &r = dev.calls[n].region;
		zassert_equal(dev.calls[n].op, Op::Write);
		zassert_false(r == kWholePanel, "frame %u rewrote the whole panel", i);
		bytes += r.bytes();
	}
	zassert_true(bytes < 40 * kFramebufferBytes / 4, "%zu bytes for 40 frames", bytes);
	zassert_equal(e.stats().frames_written, 41u);
}

// A failed partial write leaves the panel unknown: the next frame, however small its change,
// rewrites the whole panel, and from then on rectangles again.
ZTEST(display, test_a_failed_partial_write_forces_a_full_frame)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 1;
	e.write_frame(ride_frame(81, 150));
	k_sleep(K_MSEC(50));
	const int failed = dev.count() - 1;
	zassert_equal(dev.calls[failed].rc, -EIO);
	zassert_false(dev.calls[failed].region == kWholePanel, "the failed write was not partial");
	zassert_false(same(dev.ram, pages_of(ride_frame(81, 150))));

	e.write_frame(ride_frame(82, 150));
	zassert_true(e.wait_idle(1000));
	zassert_equal(dev.count(), failed + 2);
	zassert_true(dev.calls[failed + 1].region == kWholePanel);
	zassert_true(same(dev.ram, pages_of(ride_frame(82, 150))));

	e.write_frame(ride_frame(83, 150));
	zassert_true(e.wait_idle(1000));
	zassert_false(dev.calls[dev.count() - 1].region == kWholePanel);
	zassert_true(same(dev.ram, pages_of(ride_frame(83, 150))));
}

// R4: the safety net. While frames come, the first one CONFIG_XBIKE_DISPLAY_FULL_REFRESH_S after
// the last whole-panel write rewrites the whole panel, even if only a digit changed.
ZTEST(display, test_the_periodic_full_refresh_happens)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	const std::int64_t full_at = dev.calls[dev.count() - 1].ms;
	const std::int64_t period = CONFIG_XBIKE_DISPLAY_FULL_REFRESH_S * 1000LL;
	int refreshes = 0;
	std::int64_t refreshed_at = 0;
	for (std::uint16_t i = 1; i <= 15; ++i) {  // a frame every 5 s for 75 s
		k_sleep(K_MSEC(5000));
		const int n = dev.count();
		e.write_frame(ride_frame(static_cast<std::uint16_t>(80 + i), 150));
		zassert_true(e.wait_idle(1000));
		zassert_equal(dev.count(), n + 1);
		zassert_true(same(dev.ram, pages_of(ride_frame(static_cast<std::uint16_t>(80 + i), 150))));
		if (dev.calls[n].region == kWholePanel) {
			++refreshes;
			refreshed_at = dev.calls[n].ms;
		}
	}
	zassert_equal(refreshes, 1, "refreshes %d", refreshes);
	zassert_true(refreshed_at - full_at >= period && refreshed_at - full_at < period + 5000,
		     "refreshed %lld ms after the last full write", static_cast<long long>(refreshed_at - full_at));
	zassert_equal(e.stats().full_writes, 2u);
}

// R4: a failed partial write and no further frame (a static screen): after the back-off time the
// display thread rewrites the whole panel by itself with the picture that failed, then sleeps.
ZTEST(display, test_a_lit_panel_left_unknown_is_repaired_without_a_new_frame)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 1;
	e.write_frame(ride_frame(81, 150));
	k_sleep(K_MSEC(50));
	const int failed = dev.count() - 1;
	zassert_equal(dev.calls[failed].rc, -EIO);
	zassert_false(e.wait_idle(100), "idle with a garbled panel");
	zassert_true(e.wait_idle(static_cast<std::int32_t>(kBackoffMs + 500)));
	zassert_equal(dev.count(), failed + 2);
	zassert_true(dev.calls[failed + 1].region == kWholePanel);
	zassert_true(dev.calls[failed + 1].ms - dev.calls[failed].ms >= kBackoffMs);
	zassert_true(same(dev.ram, pages_of(ride_frame(81, 150))), "repaired with the wrong picture");
	// Repaired: no further wake-ups.
	const int n = dev.count();
	k_sleep(K_SECONDS(30));
	zassert_equal(dev.count(), n);
	zassert_equal(e.stats().backoffs, 0u);
}

// R4: after the back-off (three failures, bus recovery, pause) the first write is the whole panel.
ZTEST(display, test_after_a_bus_recovery_the_whole_panel_is_rewritten)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 3;
	for (std::uint16_t i = 1; i <= 3; ++i) {
		e.write_frame(ride_frame(static_cast<std::uint16_t>(80 + i), 150));
		k_sleep(K_MSEC(10));
	}
	zassert_equal(e.stats().backoffs, 1u);
	zassert_equal(atomic_get(&dev.recovers), 1);
	const int n = dev.count();
	e.write_frame(ride_frame(84, 150));  // waits out the pause in the mailbox
	zassert_true(e.wait_idle(static_cast<std::int32_t>(kBackoffMs + 500)));
	zassert_equal(dev.count(), n + 1);
	zassert_true(dev.calls[n].region == kWholePanel);
	zassert_true(same(dev.ram, pages_of(ride_frame(84, 150))));
}

// R4, the oracle under injected failures: random frames (small changes, big changes, the same
// again), power changes and failing calls. Once the thread is idle again, the panel RAM rebuilt
// from the recorded writes equals the latest frame, every time.
ZTEST(display, test_the_panel_always_ends_equal_to_the_latest_frame)
{
	// The board's write cap: whole-panel writes are 4 bands, rectangles up to 4; any call of any
	// band may fail (and scribble over the whole panel).
	static FakeDevice dev;
	dev.max_bytes = 256;
	EngineConfig config = kConfig;
	config.max_write_bytes = 256;
	DisplayEngine &e = make_engine(dev, config);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	e.set_power(UiBrightness::Dim);
	dev.fail_permille = 60;
	dev.fail_seed = 11;
	std::uint32_t rng = 7;
	const auto rnd = [&rng] {
		rng = rng * 1664525u + 1013904223u;
		return rng >> 8;
	};
	Framebuffer f = ride_frame(80, 150);
	int failures = 0;
	for (int step = 0; step < 80; ++step) {
		const std::uint32_t what = rnd() % 10;
		if (what < 6) {
			f = ride_frame(static_cast<std::uint16_t>(60 + rnd() % 60),
				       static_cast<std::uint16_t>(rnd() % 400),
				       static_cast<std::uint8_t>(rnd() % 3 == 0 ? 1 : 0));
		} else if (what < 8) {
			f = pattern(rnd());
		} else if (what == 8) {
			e.set_power(UiBrightness::Off);
			e.set_power(rnd() % 2 == 0 ? UiBrightness::Dim : UiBrightness::Full);
		}  // else: the same frame again
		e.write_frame(f);
		// Each failure is retried after the back-off time (a few in a row: a few times that).
		zassert_true(e.wait_idle(static_cast<std::int32_t>(10 * kBackoffMs)), "step %d: never idle", step);
		zassert_true(same(dev.ram, pages_of(f)), "step %d: the panel differs from the frame", step);
	}
	failures = dev.injected;
	zassert_true(failures >= 10, "failures injected: %d", failures);
	zassert_true(e.stats().errors >= 10);
	int late = 0;  // failures in band 2 or later of a multi-band write
	for (int i = 1; i < dev.count() && i < kMaxCalls; ++i) {
		late += dev.calls[i].op == Op::Write && dev.calls[i].rc != 0 && dev.calls[i - 1].op == Op::Write &&
			dev.calls[i - 1].rc == 0 && dev.calls[i].region.page0 > dev.calls[i - 1].region.page0;
	}
	zassert_true(late >= 2, "later-band failures: %d", late);
}

// Review gap: band 2, 3 and 4 of a whole-panel write (the promoted burn-in shift, the content
// known before it) and band 2 of a large rectangle fail. Each time the next frame rewrites the
// whole panel and the panel then equals it.
ZTEST(display, test_a_later_band_failing_forces_a_whole_rewrite)
{
	static FakeDevice dev;
	dev.max_bytes = 256;
	EngineConfig config = kConfig;
	config.max_write_bytes = 256;
	DisplayEngine &e = make_engine(dev, config);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	e.set_power(UiBrightness::Dim);
	std::uint16_t rpm = 80;
	e.write_frame(ride_frame(rpm, 150));
	zassert_true(e.wait_idle(1000));
	std::uint8_t shift = 0;
	const auto expect_whole_next = [&](int failed_call) {
		zassert_equal(dev.calls[failed_call].rc, -EIO);
		const int n = dev.count();
		++rpm;
		e.write_frame(ride_frame(rpm, 150, shift));  // a digit changes: would be a rectangle
		zassert_true(e.wait_idle(1000));
		zassert_equal(dev.count(), n + 4, "%d calls", dev.count() - n);
		for (int b = 0; b < 4; ++b) {
			zassert_true(dev.calls[n + b].region == (Region{static_cast<std::uint8_t>(2 * b), 2, 0, 128}));
		}
		zassert_true(same(dev.ram, pages_of(ride_frame(rpm, 150, shift))));
	};
	for (int band = 2; band <= 4; ++band) {
		// The burn-in shift moves everything: promoted to the whole panel, 4 bands.
		const int n = dev.count();
		dev.fail_at = band;
		++rpm;
		shift = static_cast<std::uint8_t>(1 - shift);
		e.write_frame(ride_frame(rpm, 150, shift));
		k_sleep(K_MSEC(50));
		zassert_equal(dev.count(), n + band, "band %d: %d calls", band, dev.count() - n);
		zassert_true(dev.calls[n + band - 1].region ==
			     (Region{static_cast<std::uint8_t>(2 * (band - 1)), 2, 0, 128}));
		expect_whole_next(n + band - 1);
	}
	// Band 2 of a large rectangle: pages 1..6 x columns 10..109 (600 B, below the promotion).
	Framebuffer f = ride_frame(rpm, 150, shift);
	e.write_frame(f);
	zassert_true(e.wait_idle(1000));
	f[1 * 8 * kRowBytes + 1] ^= 0x20;   // (10, 8): page 1
	f[55 * kRowBytes + 13] ^= 0x04;     // (109, 55): page 6
	const int n = dev.count();
	dev.fail_at = 2;
	e.write_frame(f);
	k_sleep(K_MSEC(50));
	zassert_equal(dev.count(), n + 2);
	zassert_true(dev.calls[n].region == (Region{1, 2, 10, 100}));
	zassert_true(dev.calls[n + 1].region == (Region{3, 2, 10, 100}));
	expect_whole_next(n + 1);
}

// Review gap: a power request with no new frame (the same brightness again) during the wait after a
// failed write must not repair early: no device call before backoff_ms, then the repair.
ZTEST(display, test_a_power_request_does_not_cut_the_repair_wait_short)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 1;
	e.write_frame(ride_frame(81, 150));
	k_sleep(K_MSEC(50));
	const int failed = dev.count() - 1;
	zassert_equal(dev.calls[failed].rc, -EIO);
	k_sleep(K_MSEC(1000));
	e.set_power(UiBrightness::Dim);
	k_sleep(K_MSEC(kBackoffMs - 1000 - 200));
	zassert_equal(dev.count(), failed + 1, "a call %lld ms after the failure",
		      static_cast<long long>(dev.calls[failed + 1].ms - dev.calls[failed].ms));
	zassert_true(e.wait_idle(1000));
	zassert_equal(dev.count(), failed + 2);
	zassert_true(dev.calls[failed + 1].ms - dev.calls[failed].ms >= kBackoffMs);
	zassert_true(same(dev.ram, pages_of(ride_frame(81, 150))));
}

// A lit panel left unknown, blanked, then woken inside the wait: the wake rewrites the whole panel
// at once (one attempt) instead of showing stale RAM until the back-off time has passed.
ZTEST(display, test_a_wake_repairs_an_unknown_panel_at_once)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(ride_frame(80, 150));
	zassert_true(e.wait_idle(1000));
	dev.fail_next = 1;
	e.write_frame(ride_frame(81, 150));
	k_sleep(K_MSEC(50));
	const int failed = dev.count() - 1;
	e.set_power(UiBrightness::Off);
	k_sleep(K_MSEC(500));
	e.set_power(UiBrightness::Full);  // a wake with no frame, 0.55 s after the failure
	zassert_true(e.wait_idle(500));
	expect_ops(dev, failed + 1, {Op::BlankOn, Op::Contrast, Op::BlankOff, Op::Write});
	zassert_true(dev.calls[failed + 4].region == kWholePanel);
	zassert_true(dev.calls[failed + 4].ms - dev.calls[failed].ms < 1000);
	zassert_true(same(dev.ram, pages_of(ride_frame(81, 150))));
}

// R4: the board's i2c1 concatenation buffer is 257 bytes (boards/xiao_ble.overlay): no write may
// carry more than 256 data bytes. A ride, the clear, wakes, the burn-in shift and failures, with a
// device that fails every larger write: never a write too large, and the panel equals each frame.
ZTEST(display, test_no_write_exceeds_the_concatenation_buffer)
{
	static FakeDevice dev;
	dev.max_bytes = 256;
	EngineConfig config = kConfig;
	config.max_write_bytes = 256;
	DisplayEngine &e = make_engine(dev, config);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, 0, {Op::Start, Op::BlankOn, Op::Write, Op::Write, Op::Write, Op::Write});
	e.set_power(UiBrightness::Dim);
	for (std::uint16_t i = 0; i < 30; ++i) {
		if (i == 10) {
			dev.fail_next = 1;
		}
		if (i == 20) {
			e.set_power(UiBrightness::Off);
			e.write_frame(ride_frame(90, 200));
			zassert_true(e.wait_idle(1000));
			e.set_power(UiBrightness::Full);
		}
		g_frames[1] = ride_frame(static_cast<std::uint16_t>(70 + i), 180, static_cast<std::uint8_t>(i % 7 == 0));
		e.write_frame(g_frames[1]);
		zassert_true(e.wait_idle(static_cast<std::int32_t>(kBackoffMs + 1000)));
		zassert_true(same(dev.ram, pages_of(g_frames[1])), "frame %u", i);
	}
	for (int i = 0; i < dev.count() && i < kMaxCalls; ++i) {
		if (dev.calls[i].op == Op::Write) {
			zassert_true(dev.calls[i].region.bytes() <= 256, "call %d: %zu bytes", i,
				     dev.calls[i].region.bytes());
		}
	}
	zassert_equal(e.stats().errors, 1u);
}

// D3, D4: every call fails. After 3 failures in a row the bus is recovered and left alone for the
// back-off time while newer frames replace each other in the mailbox; then one attempt per pause;
// the first success ends it.
ZTEST(display, test_every_call_failing_backs_off)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	dev.fail_rc = -EIO;

	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(1));  // contrast fails, write fails: 2 in a row
	k_sleep(K_MSEC(10));
	zassert_equal(e.stats().backoffs, 0u);
	e.write_frame(pattern(2));  // contrast fails again: 3 -> pause
	k_sleep(K_MSEC(10));
	zassert_equal(e.stats().backoffs, 1u);
	zassert_equal(atomic_get(&dev.recovers), 1);
	const int n = dev.count();
	const std::int64_t paused_at = dev.calls[n - 1].ms;

	for (int i = 0; i < 40; ++i) {  // 4 s of frames inside the 5 s pause: no bus traffic
		e.write_frame(pattern(static_cast<std::uint32_t>(10 + i)));
		k_sleep(K_MSEC(100));
	}
	zassert_equal(dev.count(), n, "the bus was used during the pause");
	zassert_false(e.wait_idle(10), "idle while frames wait");

	// One attempt per pause from now on.
	k_sleep(K_MSEC(paused_at + 4 * kBackoffMs + 100 - k_uptime_get()));
	zassert_true(dev.count() > n);
	zassert_true(dev.calls[n].ms >= paused_at + kBackoffMs, "retried %lld ms after the pause",
		     static_cast<long long>(dev.calls[n].ms - paused_at));
	const std::uint32_t pauses = e.stats().backoffs;
	zassert_true(pauses >= 4 && pauses <= 5, "backoffs %u", pauses);
	zassert_true(dev.count() - n <= 4 * 2, "calls during 4 pauses: %d", dev.count() - n);

	// The display comes back: the attempt after the pause succeeds, wakes the panel and writes the
	// frame that waited in the mailbox.
	dev.fail_rc = 0;
	const int before = dev.count();
	e.write_frame(pattern(99));
	k_sleep(K_MSEC(10));
	zassert_equal(dev.count(), before, "the pause was cut short by a new frame");
	zassert_true(e.wait_idle(static_cast<std::int32_t>(kBackoffMs + 100)));
	expect_ops(dev, before, {Op::Contrast, Op::BlankOff, Op::Write});
	zassert_true(same(dev.last_frame(), pages_of(pattern(99))));
	zassert_equal(e.stats().backoffs, pauses);
	zassert_equal(e.stats().frames_written, 1u);
}

// A pause that ends with an empty mailbox ends the run of errors' consequences: no further pause,
// no further bus recovery; the thread goes idle and lets the bus sleep (review finding).
ZTEST(display, test_a_pause_with_nothing_left_to_do_ends)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));

	dev.fail_next = 3;
	for (std::uint32_t i = 1; i <= 3; ++i) {
		e.write_frame(pattern(i));
		k_sleep(K_MSEC(10));
	}
	zassert_equal(e.stats().backoffs, 1u);
	k_sleep(K_SECONDS(60));
	zassert_equal(e.stats().backoffs, 1u, "paused again with nothing to do");
	zassert_equal(atomic_get(&dev.recovers), 1);
	zassert_true(e.wait_idle(0), "not idle after the pause");
	zassert_true(dev.suspended, "the bus was left awake");
}

// D12, D13: a failed blank is retried after the back-off time even with no new request.
ZTEST(display, test_a_failed_blank_is_retried_by_itself)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));

	const int n = dev.count();
	dev.fail_next = 1;
	e.set_power(UiBrightness::Off);
	zassert_false(e.wait_idle(100), "idle with the panel still lit");
	zassert_true(e.wait_idle(static_cast<std::int32_t>(kBackoffMs + 100)));
	expect_ops(dev, n, {Op::BlankOn, Op::BlankOn});
	zassert_equal(dev.calls[n].rc, -EIO);
	zassert_equal(dev.calls[n + 1].rc, 0);
	zassert_true(dev.calls[n + 1].ms - dev.calls[n].ms >= kBackoffMs);
	zassert_equal(e.stats().errors, 1u);
	zassert_equal(e.stats().backoffs, 0u);
}

// D1: no display at boot. The adapter disables itself; every later call returns at once and never
// reaches the device.
ZTEST(display, test_an_absent_display_disables_the_adapter)
{
	static FakeDevice dev;
	dev.start_rc = -EIO;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	const DisplayStats s = e.stats();
	zassert_true(s.disabled);
	zassert_equal(s.errors, 1u);

	const std::int64_t t0 = k_uptime_ticks();
	for (int i = 0; i < 10; ++i) {
		e.set_power(UiBrightness::Full);
		e.write_frame(pattern(1));
	}
	zassert_equal(k_uptime_ticks(), t0);
	k_sleep(K_SECONDS(1));
	zassert_equal(dev.count(), 1, "the device was called again");
	zassert_equal(e.stats().frames_dropped, 0u);
	zassert_true(e.wait_idle(0));	zassert_true(e.stats().searching, "the adapter stopped looking for the panel");
	zassert_equal(e.stats().start_retries, 0u);
	zassert_true(dev.suspended, "the bus was left awake");
}

int count_ops(const FakeDevice &dev, int from, Op op)
{
	int n = 0;
	for (int i = from; i < dev.count() && i < kMaxCalls; ++i) {
		n += dev.calls[i].op == op ? 1 : 0;
	}
	return n;
}

// D1, review A: absent at boot, connected later. The adapter keeps trying (one start() per
// back-off time); once the panel answers it is brought up asleep and cleared as at boot, then
// shows the newest request with a whole-panel write.
ZTEST(display, test_a_panel_connected_later_comes_up_with_a_full_frame)
{
	static FakeDevice dev;
	dev.start_rc = -EIO;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	zassert_true(e.stats().disabled);
	e.set_power(UiBrightness::Full);
	e.write_frame(pattern(7));
	e.write_frame(pattern(8));  // the newest wins
	k_sleep(K_MSEC(2 * kBackoffMs + kBackoffMs / 2));
	zassert_equal(count_ops(dev, 0, Op::Start), 3, "start attempts: %d", count_ops(dev, 0, Op::Start));
	zassert_equal(e.stats().start_retries, 2u);
	zassert_equal(e.stats().errors, 3u);
	zassert_true(dev.calls[1].ms - dev.calls[0].ms >= kBackoffMs, "retried too soon");

	dev.start_rc = 0;  // plugged in
	k_sleep(K_MSEC(kBackoffMs));
	zassert_true(e.wait_idle(1000));
	const DisplayStats s = e.stats();
	zassert_false(s.disabled);
	zassert_false(s.searching);
	zassert_equal(s.start_retries, 3u);
	expect_ops(dev, 3, {Op::Start, Op::BlankOn, Op::Write, Op::Contrast, Op::BlankOff, Op::Write});
	zassert_equal(dev.calls[8].region, kWholePanel, "the first frame is not a whole-panel write");
	zassert_equal(dev.calls[6].arg, kFull);
	zassert_true(same(dev.last_frame(), pages_of(pattern(8))), "not the newest frame");
	zassert_equal(s.frames_written, 1u);
	zassert_equal(s.frames_dropped, 0u);

	// From now on it is an ordinary panel.
	e.write_frame(pattern(9));
	zassert_true(e.wait_idle(1000));
	zassert_true(same(dev.last_frame(), pages_of(pattern(9))));
}

// D1, review A: a panel that NAKs its first bring-up attempts (slow power-up, a loose wire) comes
// up without a reboot and without a request to trigger it.
ZTEST(display, test_a_panel_that_fails_its_first_bring_ups_comes_up)
{
	static FakeDevice dev;
	dev.start_fail_next = 2;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	k_sleep(K_MSEC(2 * kBackoffMs + 100));
	zassert_true(e.wait_idle(1000));
	expect_ops(dev, 0, {Op::Start, Op::Start, Op::Start, Op::BlankOn, Op::Write});
	zassert_equal(dev.calls[2].rc, 0);
	zassert_false(e.stats().disabled);
	zassert_equal(e.stats().start_retries, 2u);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(3));
	zassert_true(e.wait_idle(1000));
	zassert_true(same(dev.last_frame(), pages_of(pattern(3))));
}

// D1, review A: absent for ever. One start() per back-off time and nothing else: the bus sleeps
// between attempts (idle() before each pause), the app thread's calls never wait and never wake
// the display thread, and wait_idle() (System OFF) does not wait.
ZTEST(display, test_an_absent_panel_costs_one_attempt_per_backoff)
{
	static FakeDevice dev;
	dev.start_rc = -EIO;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	const std::int64_t t0 = k_uptime_get();
	for (int i = 0; i < 60; ++i) {  // a minute of a ride's requests
		const std::int64_t before = k_uptime_ticks();
		e.set_power(i % 2 == 0 ? UiBrightness::Full : UiBrightness::Dim);
		e.write_frame(pattern(static_cast<std::uint32_t>(i)));
		zassert_true(e.wait_idle(300));
		zassert_equal(k_uptime_ticks(), before, "a request or wait_idle() waited for the bus");
		k_sleep(K_SECONDS(1));
	}
	const std::int64_t elapsed = k_uptime_get() - t0;
	const int starts = count_ops(dev, 0, Op::Start);
	zassert_equal(dev.count(), starts, "a call other than start() reached the device");
	const std::int64_t expected = 1 + (elapsed + 1000) / kBackoffMs;
	zassert_true(starts >= expected - 1 && starts <= expected, "%d attempts in %lld ms", starts,
		     static_cast<long long>(elapsed));
	for (int i = 1; i < starts; ++i) {
		zassert_true(dev.calls[i].ms - dev.calls[i - 1].ms >= kBackoffMs, "attempt %d too soon", i);
	}
	zassert_true(atomic_get(&dev.idles) >= starts, "the bus was not let go after each attempt");
	zassert_true(dev.suspended);
	zassert_equal(e.stats().frames_dropped, 0u);
	zassert_equal(e.stats().backoffs, 0u);
}

// D14, review C: the panel is lit and the thread is in its back-off pause when Off is wanted (the
// dispatcher's wait_idle(300) before System OFF). The Off gets one attempt inside the pause; it
// does not wait for the pause to end.
ZTEST(display, test_off_is_attempted_during_a_pause)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(1));
	zassert_true(e.wait_idle(1000));

	dev.fail_next = 3;  // three writes fail: a pause, the panel lit
	for (std::uint32_t i = 2; i <= 4; ++i) {
		e.write_frame(pattern(i));
		k_sleep(K_MSEC(10));
	}
	zassert_equal(e.stats().backoffs, 1u);
	e.write_frame(pattern(5));  // waits in the mailbox for the end of the pause
	const int n = dev.count();
	e.set_power(UiBrightness::Off);
	const std::int64_t t0 = k_uptime_get();
	zassert_true(e.wait_idle(300), "Off waited for the end of the pause");
	zassert_true(k_uptime_get() - t0 < 50);
	expect_ops(dev, n, {Op::BlankOn});
	zassert_equal(dev.calls[n].rc, 0);
	zassert_true(dev.suspended, "bus awake at the end");
	zassert_equal(e.stats().backoffs, 1u);
}

// D14, review C, bounded: in a pause, an Off that fails gets no second attempt in that pause, how
// many times it is asked for; the dispatcher gives up after its 300 ms.
ZTEST(display, test_a_failing_off_in_a_pause_is_tried_once)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	zassert_true(e.wait_idle(1000));

	dev.fail_rc = -EIO;
	for (std::uint32_t i = 1; i <= 2; ++i) {  // contrast is applied: writes fail
		e.write_frame(pattern(i));
		k_sleep(K_MSEC(10));
	}
	e.write_frame(pattern(3));
	k_sleep(K_MSEC(10));
	zassert_equal(e.stats().backoffs, 1u);
	const int n = dev.count();
	for (int i = 0; i < 5; ++i) {
		e.set_power(UiBrightness::Off);
		zassert_false(e.wait_idle(300));
	}
	expect_ops(dev, n, {Op::BlankOn});
	zassert_true(k_uptime_get() < dev.calls[n].ms + kBackoffMs, "the test outlived the pause");
}

// Low power: asleep with nothing pending, the display thread does not wake up at all.
ZTEST(display, test_an_idle_display_thread_never_wakes)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(1));
	e.set_power(UiBrightness::Off);
	zassert_true(e.wait_idle(1000));
	const int n = dev.count();
	const long idles = atomic_get(&dev.idles);
	k_sleep(K_SECONDS(600));
	zassert_equal(dev.count(), n);
	zassert_equal(atomic_get(&dev.idles), idles, "the thread woke up");
}

// The real ZephyrPanel through Zephyr's dummy display (deferred init, like the board's SSD1306):
// device_init runs on the display thread, the pixel format is set to MONO01, the descriptor of a
// full frame is accepted.
ZTEST(display, test_zephyr_panel_on_the_dummy_display)
{
	const device *dummy = DEVICE_DT_GET(DT_NODELABEL(xbike_display_dummy));
	zassert_false(device_is_ready(dummy), "deferred init ran at boot");
	static ZephyrPanel panel(dummy, nullptr);
	DisplayEngine &e = make_engine(panel);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	zassert_true(device_is_ready(dummy));
	display_capabilities caps{};
	display_get_capabilities(dummy, &caps);
	zassert_equal(caps.current_pixel_format, PIXEL_FORMAT_MONO01);

	e.set_power(UiBrightness::Full);
	e.write_frame(pattern(1));
	e.set_power(UiBrightness::Off);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(2));
	zassert_true(e.wait_idle(1000));
	const DisplayStats s = e.stats();
	zassert_false(s.disabled);
	zassert_equal(s.errors, 0u);
	zassert_equal(s.frames_written, 1u);
	zassert_equal(s.frames_dropped, 1u);
}

extern "C" {
extern int xbike_flaky_fail_inits;
extern int xbike_flaky_init_calls;
extern int xbike_flaky_writes;
}

// Review A on the real ZephyrPanel and the real Zephyr device model: a deferred driver init that
// fails twice is run again (device_init() alone would return -EALREADY for ever after the first
// failure) and the device ends ready, with the pixel format set and frames reaching the driver.
ZTEST(display, test_zephyr_panel_retries_a_failed_driver_init)
{
	const device *flaky = DEVICE_DT_GET(DT_NODELABEL(xbike_display_flaky));
	zassert_false(device_is_ready(flaky), "deferred init ran at boot");
	xbike_flaky_fail_inits = 2;
	static ZephyrPanel panel(flaky, nullptr);
	zassert_equal(panel.start(), -EIO);
	zassert_equal(device_init(flaky), -EALREADY, "the kernel no longer refuses a second init");
	zassert_equal(xbike_flaky_init_calls, 1);
	DisplayEngine &e = make_engine(panel);
	zassert_ok(e.init());
	zassert_true(e.wait_idle(1000));
	zassert_true(e.stats().disabled);
	zassert_equal(xbike_flaky_init_calls, 2);
	k_sleep(K_MSEC(kBackoffMs + 100));
	zassert_true(e.wait_idle(1000));
	zassert_equal(xbike_flaky_init_calls, 3);
	zassert_true(device_is_ready(flaky));
	zassert_false(e.stats().disabled);
	display_capabilities caps{};
	display_get_capabilities(flaky, &caps);
	zassert_equal(caps.current_pixel_format, PIXEL_FORMAT_MONO01);
	const int writes = xbike_flaky_writes;  // the clear
	zassert_true(writes >= 1);
	e.set_power(UiBrightness::Dim);
	e.write_frame(pattern(4));
	zassert_true(e.wait_idle(1000));
	zassert_true(xbike_flaky_writes > writes);
	// A working device is never initialised twice.
	zassert_ok(panel.start());
	zassert_equal(xbike_flaky_init_calls, 3);
}

// ---- a ride with a broken display (D3, D4, D6, D7, D17) ----------------------------------------

namespace {

constexpr int kMaxNotifies = 64;
std::int64_t g_csc_ticks[kMaxNotifies];
atomic_t g_csc_count;
atomic_t g_feeds;

class RecBle final : public BleCycling {
 public:
	int init(EventQueue &) override { return 0; }
	void notify_csc(const NotifyCsc &) override
	{
		const auto i = atomic_inc(&g_csc_count);
		if (i < kMaxNotifies) {
			g_csc_ticks[i] = k_uptime_ticks();
		}
	}
	void notify_cps(const NotifyCps &) override {}
	void set_battery_level(std::uint8_t) override {}
	void set_battery_status(const SetBatteryStatus &) override {}
	void adv_start(std::uint16_t) override {}
	void adv_stop() override {}
	void disconnect_all() override {}
};

class NullStore final : public Store {
 public:
	StoredState load() override { return StoredState{}; }
	void persist_level(const PersistLevel &) override {}
	void persist_crash_loop(const PersistCrashLoop &) override {}
	void journal_persist(const JournalPersist &) override {}
};

class NullLeds final : public Leds {
 public:
	int init() override { return 0; }
	void set(LedPattern) override {}
};

class NullPower final : public Power {
 public:
	void init_early() override {}
	BootPower measure_boot() override { return BootPower{3900, false, false}; }
	int init(EventQueue &) override { return 0; }
	void sample_battery() override {}
	void enter_low_battery() override {}
};

class CountingWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override { atomic_inc(&g_feeds); }
};

constexpr int kEdges = 80;  // 40 revolutions at 120 rpm: 20 s
std::uint64_t g_posted[kEdges];
std::uint64_t g_seen[kEdges];
atomic_t g_seen_count;
int g_edge;
K_SEM_DEFINE(g_ride_done, 0, 1);

void reed_isr(k_timer *timer)
{
	const int i = g_edge++;
	g_posted[i] = now_ticks();
	(void)post_event_from_isr(Event::of(g_posted[i], ReedEdge{i % 2 == 0}));
	if (g_edge == kEdges) {
		k_timer_stop(timer);
		k_sem_give(&g_ride_done);
	}
}
K_TIMER_DEFINE(g_reed_timer, reed_isr, nullptr);

void observe(const Event &e)
{
	if (e.type == EventType::ReedEdge) {
		const auto i = atomic_inc(&g_seen_count);
		if (i < kEdges) {
			g_seen[i] = e.ticks;
		}
	}
}

} // namespace

// The real app thread and AppCore ride for 20 s while every display call fails after hanging for
// 100 ms on the bus (the TWIM timeout) and burning 2 ms of CPU. Every reed edge arrives with its
// ISR timestamp, nothing is lost, the CSC notifications keep their 1 s period, and the display
// backs off instead of hammering the bus.
ZTEST(display, test_a_ride_with_a_failing_display)
{
	static FakeDevice bad;
	bad.fail_rc = -EIO;
	bad.bus_ms = 100;
	bad.cpu_us = 2000;
	DisplayEngine &display = make_engine(bad);
	zassert_ok(display.init());

	static RecBle ble;
	static NullStore store;
	static NullLeds leds;
	static NullPower power;
	static CountingWatchdog watchdog;
	static AppCore core;
	Adapters a;
	a.ble = &ble;
	a.store = &store;
	a.led = &leds;
	a.power = &power;
	a.watchdog = &watchdog;
	a.display = &display;
	static AppThread app(core, event_queue(), a);
	app.init();
	app.set_observer(observe);
	app.start();

	zassert_true(post_event(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
								  BootPower{3900, false, false},
								  StoredState{}))));
	zassert_true(post_event(Event::of(now_ticks(), BleConnected{1})));
	zassert_true(post_event(Event::of(now_ticks(), BleSubscribed{1, BleCharacteristic::Csc, true})));
	k_sleep(K_MSEC(10));

	const std::uint32_t lost_before = event_queue().lost();
	k_timer_start(&g_reed_timer, K_MSEC(250), K_MSEC(250));
	zassert_ok(k_sem_take(&g_ride_done, K_SECONDS(60)));
	k_sleep(K_SECONDS(2));

	// Cadence: every edge, in order, with the timestamp its ISR took.
	zassert_equal(event_queue().lost(), lost_before, "events lost");
	zassert_equal(atomic_get(&g_seen_count), kEdges);
	for (int i = 0; i < kEdges; ++i) {
		zassert_equal(g_seen[i], g_posted[i], "edge %d", i);
	}
	zassert_equal(core.accepted_pulses(), kEdges / 2);
	zassert_equal(core.state(), DeviceState::Active);

	// Notifications: at 1 Hz, each within 1 ms of its period.
	const auto notifies = static_cast<int>(atomic_get(&g_csc_count));
	zassert_true(notifies >= 18 && notifies < kMaxNotifies, "NotifyCsc %d", notifies);
	for (int i = 1; i < notifies; ++i) {
		const std::int64_t dt = g_csc_ticks[i] - g_csc_ticks[i - 1];
		zassert_true(dt >= kTicksPerSecond - 33 && dt <= kTicksPerSecond + 33,
			     "notification %d came %lld ticks after the previous one", i,
			     static_cast<long long>(dt));
	}
	zassert_true(atomic_get(&g_feeds) >= kEdges, "watchdog not fed");

	// The display: frames were sent and failed, the adapter paused instead of retrying each one.
	const DisplayStats s = display.stats();
	zassert_false(s.disabled);
	zassert_true(s.errors >= 3, "errors %u", s.errors);
	zassert_true(s.backoffs >= 2, "backoffs %u", s.backoffs);
	zassert_equal(s.frames_written, 0u);
	// About 22 s with a frame per second: without the back-off about 44 calls, with it one pass
	// (2 calls) per 5 s pause plus the start.
	zassert_true(bad.count() <= 20, "display calls %d", bad.count());

	// The display comes back (a loose wire reseated): within one pause plus a frame it shows
	// pictures again, and the ride goes on.
	bad.fail_rc = 0;
	bad.bus_ms = 0;
	bad.cpu_us = 0;
	k_sleep(K_MSEC(kBackoffMs + 1500));
	zassert_true(display.stats().frames_written >= 1, "the display never recovered");
}

// ---- shutdown (D14) and wake through the real AppCore -----------------------------------------
//
// The app thread's dispatcher (AppThread::handle -> execute) runs here on the test thread, which is
// cooperative like the app thread: the display thread runs only while the dispatcher waits.

namespace {

struct Shutdown {
	bool called = false;
	std::int64_t at_ms = 0;
	int device_calls = 0;     // fake calls recorded when System OFF was entered
	bool bus_asleep = false;  // fake.suspended at that moment
	Op last_op = Op::Start;
	int last_rc = 0;
};

class RecPower final : public Power {
 public:
	explicit RecPower(FakeDevice &dev) : dev_(dev) {}
	void init_early() override {}
	BootPower measure_boot() override { return BootPower{3900, false, false}; }
	int init(EventQueue &) override { return 0; }
	void sample_battery() override {}
	void enter_low_battery() override
	{
		off.called = true;
		off.at_ms = k_uptime_get();
		off.device_calls = dev_.count();
		off.bus_asleep = dev_.suspended;
		if (off.device_calls > 0) {
			off.last_op = dev_.calls[off.device_calls - 1].op;
			off.last_rc = dev_.calls[off.device_calls - 1].rc;
		}
	}
	Shutdown off;

 private:
	FakeDevice &dev_;
};

// Timers armed by the core post into this queue; nobody reads it (the test drives the time).
XBIKE_EVENT_MSGQ_DEFINE(g_side_msgq, 64);
EventQueue g_side_queue(&g_side_msgq);

struct Rig {
	Rig(FakeDevice &dev, DisplayEngine &display) : power(dev)
	{
		static RecBle ble;
		static NullStore store;
		static NullLeds leds;
		static CountingWatchdog watchdog;
		Adapters a;
		a.ble = &ble;
		a.store = &store;
		a.led = &leds;
		a.power = &power;
		a.watchdog = &watchdog;
		a.display = &display;
		app = new (app_mem) AppThread(core, g_side_queue, a);
		app->init();
	}
	void boot(std::uint16_t mv)
	{
		app->handle(Event::of(now_ticks(), make_boot(ResetInfo{ResetReason::PowerOn, 0},
							     BootPower{mv, false, false},
							     StoredState{})));
	}
	// A short press of Up at `t`, with the debounce deadlines the core asks for.
	void press(std::uint64_t t)
	{
		const std::uint64_t ms = kTicksPerSecond / 1000;
		app->handle(Event::of(t, ButtonEdge{ButtonId::Up, true}));
		app->handle(Event::of(t + 25 * ms, Tick{TickKind::Deadline}));
		app->handle(Event::of(t + 100 * ms, ButtonEdge{ButtonId::Up, false}));
		app->handle(Event::of(t + 125 * ms, Tick{TickKind::Deadline}));
	}

	AppCore core;
	RecPower power;
	AppThread *app = nullptr;
	alignas(AppThread) unsigned char app_mem[sizeof(AppThread)];
};

int find_op(const FakeDevice &dev, int from, Op op)
{
	for (int i = from; i < dev.count(); ++i) {
		if (dev.calls[i].op == op) {
			return i;
		}
	}
	return -1;
}

} // namespace

// D22 end to end: asleep, a button press wakes the display. The device sees the contrast, the
// unblank and then a frame, and that frame is the core's current screen.
ZTEST(display, test_a_button_wakes_the_panel_with_the_current_screen)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	static Rig rig(dev, e);
	rig.boot(3900);
	// The boot mark (R5: 1.5 s, dimmed) ends at its deadline: the panel is dark again.
	const std::uint64_t t = now_ticks() + 2 * kTicksPerSecond;
	rig.app->handle(Event::of(t, Tick{TickKind::Deadline}));
	zassert_true(e.wait_idle(1000));
	const int n = dev.count();

	rig.press(t + 1);
	zassert_true(e.wait_idle(1000));
	const int contrast = find_op(dev, n, Op::Contrast);
	const int unblank = find_op(dev, n, Op::BlankOff);
	const int write = find_op(dev, n, Op::Write);
	zassert_true(contrast >= 0 && unblank > contrast && write > unblank,
		     "order: contrast %d, unblank %d, write %d", contrast, unblank, write);
	zassert_equal(dev.calls[contrast].arg, kFull, "a press wakes to full brightness");
	zassert_true(same(dev.last_frame(), pages_of(rig.core.framebuffer())),
		     "the panel does not show the current screen");
	zassert_true(e.stats().frames_written >= 1);
}

// D14: the panel is lit and the battery runs out. The blank reaches the panel and the bus is
// asleep BEFORE System OFF is entered.
ZTEST(display, test_low_battery_blanks_the_panel_before_system_off)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	static Rig rig(dev, e);
	rig.boot(3900);
	rig.press(now_ticks());
	zassert_true(e.wait_idle(1000));
	zassert_true(find_op(dev, 3, Op::BlankOff) >= 0, "never lit");
	dev.bus_ms = 25;

	for (int i = 0; i < 20 && !rig.power.off.called; ++i) {
		rig.app->handle(Event::of(now_ticks(), BatterySample{3200, false, false}));
	}
	zassert_true(rig.power.off.called, "no System OFF");
	zassert_equal(rig.power.off.last_op, Op::BlankOn, "last display call before System OFF");
	zassert_equal(rig.power.off.last_rc, 0);
	zassert_true(rig.power.off.bus_asleep, "bus awake at System OFF");
}

// D14 bounded: every display call fails after 25 ms on the bus. The wait gives up after 300 ms
// and System OFF is entered anyway.
ZTEST(display, test_a_failing_display_never_holds_up_system_off)
{
	static FakeDevice dev;
	DisplayEngine &e = make_engine(dev);
	ready(e, dev);
	static Rig rig(dev, e);
	rig.boot(3900);
	rig.press(now_ticks());
	zassert_true(e.wait_idle(1000));
	dev.fail_rc = -EIO;
	dev.bus_ms = 25;

	std::int64_t t0 = 0;
	for (int i = 0; i < 20 && !rig.power.off.called; ++i) {
		t0 = k_uptime_get();
		rig.app->handle(Event::of(now_ticks(), BatterySample{3200, false, false}));
	}
	zassert_true(rig.power.off.called, "no System OFF");
	const std::int64_t waited = rig.power.off.at_ms - t0;
	zassert_true(waited >= 300 && waited <= 330, "waited %lld ms", static_cast<long long>(waited));
}

// D14, D1: no display. The dispatcher does not wait at all, and the bus was left asleep.
ZTEST(display, test_an_absent_display_does_not_delay_system_off)
{
	static FakeDevice dev;
	dev.start_rc = -EIO;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());
	k_sleep(K_MSEC(10));
	zassert_true(e.stats().disabled);
	static Rig rig(dev, e);
	const std::int64_t t0 = k_uptime_ticks();
	rig.boot(3200);
	zassert_true(rig.power.off.called);
	zassert_equal(k_uptime_ticks(), t0, "System OFF was delayed");
	zassert_true(rig.power.off.bus_asleep, "an absent display left the bus awake");
}

// D14 at boot: below 3.30 V the Boot event ends in System OFF while the display thread is still
// bringing the panel up. The dispatcher waits until the panel is blank and the bus asleep.
ZTEST(display, test_low_battery_at_boot_waits_for_the_starting_display)
{
	static FakeDevice dev;
	dev.bus_ms = 25;
	DisplayEngine &e = make_engine(dev);
	zassert_ok(e.init());  // main() does this just before the Boot event
	static Rig rig(dev, e);
	const std::int64_t t0 = k_uptime_get();
	rig.boot(3200);
	zassert_true(rig.power.off.called);
	zassert_true(rig.power.off.at_ms - t0 < 300, "waited too long");
	const int blank = find_op(dev, 0, Op::BlankOn);
	zassert_true(blank >= 0, "never blanked");
	zassert_equal(dev.calls[blank].rc, 0);
	zassert_equal(rig.power.off.device_calls, 3, "start, blank, clear");
	zassert_true(rig.power.off.bus_asleep);
}

// The null adapter (builds without a panel) links with the whole interface: no wait, no counters.
ZTEST(display, test_the_null_adapter_links_and_never_waits)
{
	Display &null_display = display_adapter();
	zassert_ok(null_display.init());
	const std::int64_t t0 = k_uptime_ticks();
	null_display.set_power(UiBrightness::Off);
	zassert_true(null_display.wait_idle(300));
	zassert_equal(k_uptime_ticks(), t0);
	const DisplayStats s = display_stats();
	zassert_true(s.disabled);
	zassert_equal(s.frames_written, 0u);
}
