// Performance counters for the bench (perf_stats.h, docs/perf-ledger.md). Built only with
// CONFIG_XBIKE_PERF_STATS (debug and bench images).
//
// Cost: each hook is two cycle-counter reads, one k_uptime_ticks() and a few additions under a
// k_spinlock (interrupts masked for a few dozen cycles); nothing allocates, logs or blocks. The
// cost of handled() itself is measured on every call (hook_ns in the block). The one expensive part
// is frame(): it renders the core's current view once more into a private buffer to time render()
// (the core's own render runs inside handle(), where it cannot be separated without a hook in the
// hardware-free core). That doubles the render work of a debug/bench image (one extra render per
// DisplayFrame, at most about once a second while riding); its time is subtracted from exec, and
// btn_frame is stamped before it. A release image has none of it. It also lets the bench time
// render() with no panel attached: the core emits DisplayFrame whatever the adapter does with it.
// The print runs on its own preemptible thread (CONFIG_XBIKE_PERF_STATS_THREAD_PRIORITY, default
// 14, below every thread that matters), not on the system work queue, which is cooperative in this
// build: four long printk lines over USB CDC there could hold off the cooperative app thread. The
// spinlock is held only to copy the window out; formatting and printing happen outside it.
#include "perf_stats.h"

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include <cstdarg>
#include <cstring>

#include <xbike/screen_render.h>

#include "event_queue.h"

namespace xbike::app::perf {

namespace {

k_spinlock g_lock;
Snapshot g_win;            // the window being collected
std::uint32_t g_seq = 0;
std::int64_t g_win_start_ms = 0;
std::int64_t g_press_ticks = -1;  // a press edge waiting for its frame (-1 = none)
// Panel state accounting (display thread).
bool g_panel_on = false;
std::int64_t g_panel_since_ms = 0;
#if defined(CONFIG_SCHED_THREAD_USAGE_ALL)
// CPU load from the thread runtime stats (cycles of k_cycle_get_32).
std::uint64_t g_cpu_exec0 = 0, g_cpu_idle0 = 0;
#endif
k_tid_t g_app_tid = nullptr, g_display_tid = nullptr;
std::size_t g_app_stack = 0, g_display_stack = 0;
Framebuffer g_scratch;  // the timing render's output (app thread only)
std::uint32_t g_self_cycles = 0;  // frame()'s own cost since the last executed() (app thread only)
std::uint32_t g_hook_cycles = 0;  // the previous handled() call's own cost (app thread only)
bool g_hook_valid = false;

K_THREAD_STACK_DEFINE(g_print_stack, 1536);
k_thread g_print_thread;

std::uint32_t elapsed_us(const Stamp &s) { return cycles_to_us(cycles() - s.cycles); }

std::uint32_t cycles_to_ns(std::uint32_t c)
{
#if defined(CONFIG_CPU_CORTEX_M_HAS_DWT)
	constexpr std::uint64_t kHz = DT_PROP_OR(DT_PATH(cpus, cpu_0), clock_frequency, 64000000);
	return static_cast<std::uint32_t>(static_cast<std::uint64_t>(c) * 1000000000ULL / kHz);
#else
	return static_cast<std::uint32_t>(k_cyc_to_ns_floor64(c));
#endif
}

std::uint32_t ticks_to_us(std::int64_t ticks)
{
	return ticks <= 0 ? 0u : static_cast<std::uint32_t>(k_ticks_to_us_floor64(static_cast<std::uint64_t>(ticks)));
}

void account_panel(std::int64_t now_ms)
{
	const auto ms = static_cast<std::uint32_t>(now_ms - g_panel_since_ms);
	(g_panel_on ? g_win.panel_on_ms : g_win.panel_off_ms) += ms;
	g_panel_since_ms = now_ms;
}

void cpu_sample(Snapshot &s, bool reset)
{
#if defined(CONFIG_SCHED_THREAD_USAGE_ALL)
	k_thread_runtime_stats_t st{};
	if (k_thread_runtime_stats_all_get(&st) == 0) {
		const std::uint64_t exec = st.execution_cycles - g_cpu_exec0;
		const std::uint64_t idle = st.idle_cycles - g_cpu_idle0;
		s.cpu_permille = exec == 0 ? 0 : static_cast<int>(1000 * (exec - (idle > exec ? exec : idle)) / exec);
		if (reset) {
			g_cpu_exec0 = st.execution_cycles;
			g_cpu_idle0 = st.idle_cycles;
		}
	}
#else
	ARG_UNUSED(s);
	ARG_UNUSED(reset);
#endif
}

void stack_sample(Snapshot &s)
{
#if defined(CONFIG_INIT_STACKS) && defined(CONFIG_THREAD_STACK_INFO)
	size_t unused = 0;
	if (g_app_tid != nullptr && k_thread_stack_space_get(g_app_tid, &unused) == 0) {
		s.stack_app_size = static_cast<std::uint32_t>(g_app_stack);
		s.stack_app_used = static_cast<std::uint32_t>(g_app_stack - unused);
	}
	if (g_display_tid != nullptr && k_thread_stack_space_get(g_display_tid, &unused) == 0) {
		s.stack_display_size = static_cast<std::uint32_t>(g_display_stack);
		s.stack_display_used = static_cast<std::uint32_t>(g_display_stack - unused);
	}
#else
	ARG_UNUSED(s);
#endif
}

void print_thread(void *, void *, void *)
{
	k_sleep(K_SECONDS(CONFIG_XBIKE_PERF_STATS_FIRST_S));
	for (;;) {
		print_block();
		k_sleep(K_SECONDS(CONFIG_XBIKE_PERF_STATS_PERIOD_S));
	}
}

const char *const kEventKeys[kEventTypes] = {
	"h_reed", "h_tick", "h_setp", "h_mode", "h_conn", "h_disc",
	"h_sub", "h_batt", "h_thr", "h_matter", "h_boot", "h_btn", "h_grip",
};

// Appends to buf[at..]; a line that would not fit is cut (never written past `size`).
int append(char *buf, std::size_t size, int at, const char *fmt, ...)
{
	if (at < 0 || static_cast<std::size_t>(at) >= size - 1) {
		return at;
	}
	va_list ap;
	va_start(ap, fmt);
	const int n = vsnprintk(buf + at, size - static_cast<std::size_t>(at), fmt, ap);
	va_end(ap);
	if (n < 0) {
		return at;
	}
	const int end = at + n;
	return static_cast<std::size_t>(end) >= size ? static_cast<int>(size - 1) : end;
}

// Appends " key=n/avg/max" (or n/min/avg/max).
int add_timing(char *buf, std::size_t size, int at, const char *key, const Timing &t, bool with_min = false)
{
	if (with_min) {
		return append(buf, size, at, " %s=%u/%u/%u/%u", key, t.n, t.n == 0 ? 0u : t.min_us, t.avg_us(),
			      t.max_us);
	}
	return append(buf, size, at, " %s=%u/%u/%u", key, t.n, t.avg_us(), t.max_us);
}

} // namespace

std::uint32_t cycles_to_us(std::uint32_t c)
{
#if defined(CONFIG_CPU_CORTEX_M_HAS_DWT)
	// The nRF52840 core always runs at 64 MHz; its devicetree node has no clock-frequency.
	constexpr std::uint32_t kCyclesPerUs = DT_PROP_OR(DT_PATH(cpus, cpu_0), clock_frequency, 64000000) / 1000000U;
	static_assert(kCyclesPerUs > 0, "CPU clock below 1 MHz");
	return c / kCyclesPerUs;
#else
	return k_cyc_to_us_floor32(c);
#endif
}

void init()
{
#if defined(CONFIG_CPU_CORTEX_M_HAS_DWT)
#if defined(DCB)
	DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
#else
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
#endif
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	g_win = Snapshot{};
	g_win_start_ms = k_uptime_get();
	g_panel_since_ms = g_win_start_ms;
	k_spin_unlock(&g_lock, key);
	Snapshot dummy;
	cpu_sample(dummy, true);
	k_thread_create(&g_print_thread, g_print_stack, K_THREAD_STACK_SIZEOF(g_print_stack), print_thread,
			nullptr, nullptr, nullptr, CONFIG_XBIKE_PERF_STATS_THREAD_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&g_print_thread, "perf");
}

void queue_depth(const EventQueue &events)
{
	const std::uint32_t depth = events.used() + 1;
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	if (depth > g_win.queue_hw) {
		g_win.queue_hw = depth;
	}
	k_spin_unlock(&g_lock, key);
}

void handled(const Event &e, const Stamp &s, std::size_t commands)
{
	const std::uint32_t entry = cycles();
	const std::uint32_t us = cycles_to_us(entry - s.cycles);
	const auto type = static_cast<std::size_t>(e.type);
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	if (type < kEventTypes) {
		g_win.handle[type].add(us);
	}
	++g_win.events;
	g_win.commands += static_cast<std::uint32_t>(commands);
	switch (e.type) {
	case EventType::ReedEdge:
		g_win.reed_latency.add(ticks_to_us(s.ticks - static_cast<std::int64_t>(e.ticks)));
		break;
	case EventType::Tick:
		++(e.tick.kind == TickKind::Periodic ? g_win.ticks_periodic : g_win.ticks_deadline);
		break;
	case EventType::ButtonEdge:
		if (e.button.pressed && g_press_ticks < 0) {
			g_press_ticks = static_cast<std::int64_t>(e.ticks);
		}
		break;
	default:
		break;
	}
	// A press that drew nothing within 2 s (e.g. a level already at its limit) is forgotten.
	if (g_press_ticks >= 0 && s.ticks - g_press_ticks > 2 * CONFIG_SYS_CLOCK_TICKS_PER_SEC) {
		g_press_ticks = -1;
	}
	if (g_hook_valid) {
		g_win.hook_ns.add(cycles_to_ns(g_hook_cycles));
	}
	k_spin_unlock(&g_lock, key);
	// This call's own cost, recorded with the next one (app thread only).
	g_hook_cycles = cycles() - entry;
	g_hook_valid = true;
}

void feed_wake()
{
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	++g_win.wdt_wakes;
	k_spin_unlock(&g_lock, key);
}

void executed(const Stamp &s)
{
	const std::uint32_t spent = cycles() - s.cycles;
	const std::uint32_t us = cycles_to_us(spent > g_self_cycles ? spent - g_self_cycles : 0);
	g_self_cycles = 0;
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	g_win.execute.add(us);
	k_spin_unlock(&g_lock, key);
}

void frame(const AppCore &core)
{
	const Stamp s = begin();  // also the hand-off time for btn_frame: before the timing render
	render(core.ui_view(), g_scratch);
	const std::uint32_t us = elapsed_us(s);
	const bool same = std::memcmp(g_scratch.data(), core.framebuffer().data(), g_scratch.size()) == 0;
	const std::int64_t now = s.ticks;
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	g_win.render.add(us);
	++g_win.frames;
	if (!same) {
		++g_win.render_mismatch;
	}
	if (g_press_ticks >= 0) {
		g_win.button_to_frame.add(ticks_to_us(now - g_press_ticks));
		g_press_ticks = -1;
	}
	k_spin_unlock(&g_lock, key);
	g_self_cycles += cycles() - s.cycles;  // subtracted from exec
}

void display_write(const Stamp &s, bool ok, bool whole, std::uint32_t bytes, std::uint32_t writes)
{
	const std::uint32_t cpu_us = elapsed_us(s);
	const std::uint32_t us = ticks_to_us(k_uptime_ticks() - s.ticks);  // includes the WFI wait
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	g_win.display_write.add(us);
	g_win.display_write_cpu.add(cpu_us);
	if (ok) {
		g_win.display_bytes += bytes;
		g_win.display_transactions += 2u * writes;
		if (whole) {
			g_win.display_full.add(us);
		} else {
			++g_win.display_partial;
		}
	} else {
		++g_win.display_write_errors;
	}
	k_spin_unlock(&g_lock, key);
}

void display_skip()
{
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	++g_win.display_skipped;
	k_spin_unlock(&g_lock, key);
}

void panel_power(bool on)
{
	const std::int64_t now = k_uptime_get();
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	if (on != g_panel_on) {
		account_panel(now);
		g_panel_on = on;
	}
	k_spin_unlock(&g_lock, key);
}

void watch_app_thread(k_tid_t tid, std::size_t stack_size)
{
	g_app_tid = tid;
	g_app_stack = stack_size;
}

void watch_display_thread(k_tid_t tid, std::size_t stack_size)
{
	g_display_tid = tid;
	g_display_stack = stack_size;
}

Snapshot snapshot(bool reset)
{
	const std::int64_t now = k_uptime_get();
	const k_spinlock_key_t key = k_spin_lock(&g_lock);
	account_panel(now);
	Snapshot s = g_win;
	s.seq = ++g_seq;
	s.up_s = static_cast<std::uint32_t>(now / 1000);
	s.win_ms = static_cast<std::uint32_t>(now - g_win_start_ms);
	if (reset) {
		g_win = Snapshot{};
		g_win_start_ms = now;
	}
	k_spin_unlock(&g_lock, key);
	s.lost_total = event_queue().lost();
	cpu_sample(s, reset);
	stack_sample(s);
	return s;
}

int format_line(const Snapshot &s, int part, char *buf, std::size_t size)
{
	if (size == 0) {
		return 0;
	}
	int at = append(buf, size, 0, "perf: seq=%u", s.seq);
	switch (part) {
	case 0:
		at = append(buf, size, at,
			       " v=2 up=%u win_ms=%u ev=%u cmd=%u tick_p=%u tick_d=%u wdt_wake=%u qhw=%u lost_total=%u",
			       s.up_s, s.win_ms, s.events, s.commands, s.ticks_periodic, s.ticks_deadline, s.wdt_wakes,
			       s.queue_hw, s.lost_total);
		break;
	case 1:
		for (std::size_t i = 0; i < kEventTypes; ++i) {
			if (s.handle[i].n != 0) {
				at = add_timing(buf, size, at, kEventKeys[i], s.handle[i]);
			}
		}
		at = add_timing(buf, size, at, "exec", s.execute);
		at = add_timing(buf, size, at, "hook_ns", s.hook_ns);
		break;
	case 2:
		at = add_timing(buf, size, at, "reed_lat", s.reed_latency);
		at = add_timing(buf, size, at, "btn_frame", s.button_to_frame);
		at = add_timing(buf, size, at, "render", s.render);
		at = append(buf, size, at, " frames=%u render_mismatch=%u", s.frames,
			       s.render_mismatch);
		break;
	case 3:
		at = add_timing(buf, size, at, "disp_wr", s.display_write, true);
		at = add_timing(buf, size, at, "disp_wr_cpu", s.display_write_cpu, true);
		at = add_timing(buf, size, at, "disp_full", s.display_full, true);
		at = append(buf, size, at, " disp_part=%u disp_skip=%u disp_tx=%u", s.display_partial,
			       s.display_skipped, s.display_transactions);
		at = append(buf, size, at,
			       " disp_bytes=%u disp_err=%u panel_on_ms=%u panel_off_ms=%u cpu_pm=%d stk_app=%u/%u "
			       "stk_disp=%u/%u",
			       s.display_bytes, s.display_write_errors, s.panel_on_ms, s.panel_off_ms, s.cpu_permille,
			       s.stack_app_used, s.stack_app_size, s.stack_display_used, s.stack_display_size);
		break;
	default:
		return 0;
	}
	return at < 0 ? 0 : at;
}

void print_block()
{
	// Static: the system work queue's stack is small. Only the print work (and tests) call this.
	static Snapshot s;
	static char line[400];
	s = snapshot(true);
	for (int part = 0; part < kLines; ++part) {
		if (format_line(s, part, line, sizeof(line)) > 0) {
			printk("%s\n", line);
		}
	}
}

} // namespace xbike::app::perf
