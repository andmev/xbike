#pragma once
// Performance counters for the bench (docs/perf-ledger.md): cheap counters and cycle-counter
// timings of the app thread, the core, the display thread and the system, printed as one block of
// `perf:` lines on the debug console 10 s after boot and then every CONFIG_XBIKE_PERF_STATS_PERIOD_S.
//
// Compiled only with CONFIG_XBIKE_PERF_STATS (default y in debug and bench, impossible in release:
// Kconfig dependency on CONFIG_XBIKE_DEBUG_BUILD plus the CMake check). Without it every hook below
// is an empty inline function taking only references, and Stamp is an empty struct: the call sites
// compile to nothing and a release image is byte-for-byte what it was without the hooks.
//
// The hooks never run in an interrupt and never touch the reed path: the reed latency is computed
// on the app thread from the timestamp the ISR already puts in every event (now_ticks() at the
// edge), so the timestamps the core sees are unchanged.
//
// Clocks, per metric:
//   DWT cycle counter (64 MHz, 15.6 ns; enabled by init()) for short spans that run on the CPU
//   without sleeping: handle(), exec, render, the hook's own cost, and disp_wr_cpu.
//   DECISION: not k_cycle_get_32(), which on the nRF52 counts the 32768 Hz RTC (30.5 us steps).
//   Elsewhere (native_sim) k_cycle_get_32() and k_cyc_to_us_floor32().
//   Kernel ticks (32768 Hz, 30.5 us) for everything that may include sleep or waiting: disp_wr (the
//   display thread blocks in WFI for the ~23 ms TWIM transfer, and the DWT counter is not
//   guaranteed to run while the core sleeps, so a DWT time would under-report it), and the
//   latencies from an event's timestamp (reed_lat, btn_frame), which the ISR took in ticks.
//   disp_wr and disp_wr_cpu are both printed so the board can cross-check them.
//
// Output format (stable; parsed by tools/fw/parse_perf.py): every line starts with "perf: ", then
// space-separated key=value pairs. All lines of one block carry the same seq=. A value is an integer
// or a list of integers joined by '/': "n/avg/max" for timings (microseconds unless the key says
// otherwise), "n/min/avg/max" for the display write times (disp_wr, disp_wr_cpu, disp_full). v=2
// since R4 (disp_full, disp_part, disp_skip, disp_tx added). Counters cover the window since the
// previous block (win_ms) unless named *_total.
#include <cstddef>
#include <cstdint>

#if defined(CONFIG_XBIKE_PERF_STATS)
#include <zephyr/kernel.h>
#if defined(CONFIG_CPU_CORTEX_M_HAS_DWT)
#include <cmsis_core.h>
#endif
#endif

#include <xbike/app_core.h>
#include <xbike/app_events.h>

namespace xbike::app {
class EventQueue;
}

namespace xbike::app::perf {

// Bytes on the I2C bus for the whole panel in one write: the SSD1306 driver (NCS v3.4.2) sends 8
// addressing command bytes and the 1024 data bytes, each transaction with its address and control
// byte: (1 + 1 + 8) + (1 + 1 + 1024). Since R4 the adapter sends rectangles and splits the whole
// panel into bands (display/panel_control.h); this stays the reference size.
inline constexpr std::uint32_t kFullFrameBusBytes = 1036;

// One timing: count, total and extremes in microseconds.
struct Timing {
	std::uint32_t n = 0;
	std::uint64_t total_us = 0;
	std::uint32_t min_us = UINT32_MAX;
	std::uint32_t max_us = 0;
	void add(std::uint32_t us)
	{
		++n;
		total_us += us;
		if (us < min_us) min_us = us;
		if (us > max_us) max_us = us;
	}
	std::uint32_t avg_us() const { return n == 0 ? 0 : static_cast<std::uint32_t>(total_us / n); }
};

inline constexpr std::size_t kEventTypes = static_cast<std::size_t>(EventType::GripEdge) + 1;  // the last EventType

struct Snapshot {
	std::uint32_t seq = 0;
	std::uint32_t up_s = 0;
	std::uint32_t win_ms = 0;
	// App thread and core.
	Timing handle[kEventTypes];      // AppCore::handle per event type (core only, no adapter calls)
	Timing execute;                  // executing one event's commands, minus the timing render
	Timing hook_ns;                  // cost of the handled() hook itself, nanoseconds (DWT)
	std::uint32_t wdt_wakes = 0;     // app thread woke for the watchdog feed with no event
	std::uint32_t events = 0;        // events handled
	std::uint32_t commands = 0;      // commands emitted by the core
	std::uint32_t ticks_periodic = 0;  // 1 Hz timer expiries handled (wake-ups)
	std::uint32_t ticks_deadline = 0;  // one-shot timer expiries handled (wake-ups)
	std::uint32_t queue_hw = 0;      // most events in the queue at a take (this window)
	std::uint32_t lost_total = 0;    // events dropped by a full queue since boot
	Timing reed_latency;             // reed edge timestamp (ISR) -> handle() start, us
	Timing button_to_frame;          // button press edge -> DisplayFrame handed to the adapter, us
	// Rendering (timed again on the app thread for each DisplayFrame; see perf_stats.cpp).
	Timing render;
	std::uint32_t render_mismatch = 0;  // the timing render differed from the core's frame (bug)
	std::uint32_t frames = 0;           // DisplayFrame commands executed
	// Display thread.
	// One frame sent: all its device writes (2 I2C transactions each), kernel ticks.
	Timing display_write;
	Timing display_write_cpu;  // the same on the DWT counter (stops in WFI on some parts)
	Timing display_full;       // the frames that rewrote the whole panel (clear, wake, refresh,
				   // repair, failure), kernel ticks: their bytes are known
	std::uint32_t display_partial = 0;       // frames sent as a rectangle
	std::uint32_t display_skipped = 0;       // frames identical to the panel: nothing sent
	std::uint32_t display_transactions = 0;  // I2C transactions of accepted frame writes
	std::uint32_t display_bytes = 0;         // their bytes on the bus
	std::uint32_t display_write_errors = 0;
	std::uint32_t panel_on_ms = 0;
	std::uint32_t panel_off_ms = 0;
	// System.
	int cpu_permille = -1;  // busy share of the CPU (thread runtime stats), -1 = not available
	std::uint32_t stack_app_used = 0, stack_app_size = 0;
	std::uint32_t stack_display_used = 0, stack_display_size = 0;
};

#if defined(CONFIG_XBIKE_PERF_STATS)

struct Stamp {
	std::uint32_t cycles;
	std::int64_t ticks;
};

inline std::uint32_t cycles()
{
#if defined(CONFIG_CPU_CORTEX_M_HAS_DWT)
	return DWT->CYCCNT;
#else
	return k_cycle_get_32();
#endif
}

inline Stamp begin() { return Stamp{cycles(), k_uptime_ticks()}; }

std::uint32_t cycles_to_us(std::uint32_t cycles);

// Starts the cycle counter and the periodic print. Call once from main() (or a test).
void init();
// After a take(): the queue held `events.used() + 1` events just before it.
void queue_depth(const EventQueue &events);
// After AppCore::handle(e): its time since `s`, the commands it emitted.
void handled(const Event &e, const Stamp &s, std::size_t commands);
// After the app thread executed one event's commands (the timing render of frame() is excluded).
void executed(const Stamp &s);
// A DisplayFrame is being handed to the adapter: stamps btn_frame first, then times a render of
// the same view (bench only); its own cost is later subtracted from exec.
void frame(const AppCore &core);
// The app thread's take() timed out: it woke only to feed the watchdog.
void feed_wake();
// Display thread: a frame (or a repair) went to the panel, starting at `s`, in `writes` device
// writes and `bytes` on the bus; `ok` = all accepted; `whole` = the whole panel.
void display_write(const Stamp &s, bool ok, bool whole, std::uint32_t bytes, std::uint32_t writes);
// Display thread: a frame identical to what the panel shows was not sent.
void display_skip();
// Display thread: the panel is now lit (Dim/Full) or blanked.
void panel_power(bool on);
// Threads whose stack high-water mark the block reports.
void watch_app_thread(k_tid_t tid, std::size_t stack_size);
void watch_display_thread(k_tid_t tid, std::size_t stack_size);

// The counters since the last snapshot (reset = true starts a new window). For the print and tests.
Snapshot snapshot(bool reset);
// Writes line `part` (0..kLines-1) of the block for `s` into `buf`; returns its length (0 = none).
inline constexpr int kLines = 4;
int format_line(const Snapshot &s, int part, char *buf, std::size_t size);
// Prints one block now (also what the periodic work does).
void print_block();

#else  // no perf stats: everything below compiles to nothing.

struct Stamp {};
inline Stamp begin() { return Stamp{}; }
inline void init() {}
inline void queue_depth(const EventQueue &) {}
inline void handled(const Event &, const Stamp &, std::size_t) {}
inline void executed(const Stamp &) {}
inline void frame(const AppCore &) {}
inline void feed_wake() {}
inline void display_write(const Stamp &, bool, bool, std::uint32_t, std::uint32_t) {}
inline void display_skip() {}
inline void panel_power(bool) {}
template <typename Tid>
inline void watch_app_thread(Tid, std::size_t) {}
template <typename Tid>
inline void watch_display_thread(Tid, std::size_t) {}

#endif

} // namespace xbike::app::perf
