// Bench diagnostic: probe of the bike's hand-grip heart-rate board (SH601-M1, header "+ E O -").
// Linked only when CONFIG_XBIKE_PULSE_PROBE=y (bench.conf; Kconfig.xbike makes it depend on
// CONFIG_XBIKE_DEBUG_BUILD and CMakeLists.txt rejects it in a release image). Self-contained: it
// starts from a SYS_INIT, so no other file knows about it.
//
// Wiring (tools/hil/README.md): + -> 3V3, - -> GND, O -> D6 (P1.11), E -> D7 (P1.12); pins come from
// the xbike_pulse_probe node in boards/xiao_ble.overlay.
//
//   D6 (O): input, no pull, interrupt on both edges. The ISR stores (tick, level) in a ring buffer
//           and does nothing else (no logging).
//   D7 (E): a repeating script, 40 s per phase:  "E input"  ->  "E HIGH"  ->  "E LOW"  -> ...
//           In the input phase E sits at whatever the board makes of it (no pull); the level is read
//           and logged every second. A driven phase first passes through input for 1 s and only then
//           drives; E never jumps from HIGH to LOW directly.
//           With CONFIG_XBIKE_PULSE_PROBE_E_REPLAY the E script is instead the stock console's start-up
//           pattern: 30 bursts, one per second, of 12 x (10 ms high, 10 ms low), E low between bursts,
//           then E held high (schedule in pulse_probe_replay.h). A k_timer with absolute tick timeouts
//           sets the edges (error well under 0.5 ms); the timer callback logs nothing, it only records
//           the edge in the ring and the work item prints it.
//   CONFIG_XBIKE_PULSE_PROBE_LISTEN: E and O are inputs, no pull on O unless
//           CONFIG_XBIKE_PULSE_PROBE_LISTEN_PULLUP (internal pull-up on O; E stays a plain input).
//
// Log lines (the debug console is the USB serial port):
//   probe: phase=<n> "<name>" start t=<ms>
//   probe: phase=<n> t=<ms> E=<0|1> O=<0|1>               once a second
//   pulse: t=<ms> level=<0|1> dt_prev_same_edge=<ms|na> ticks=<32768 Hz ticks>   one per edge of O
//   epin:  t=<ms> level=<0|1> ticks=<ticks>                one per edge of E (listen mode, E replay)
//   probe: E replay burst <n>/30   and   probe: E replay done, E held high
//   probe: phase=<n> summary rises=.. falls=.. high_ms(n/min/med/max)=.. low_ms(..)=..
//          rise_dt_ms(..)=.. fall_dt_ms(..)=.. bpm_if_rise=.. bpm_if_fall=.. overflow=..
// Every edge is printed: the work item runs every 100 ms and prints at most 16 lines a run (the
// deferred log buffer is small); what is left stays in the 512-entry ring (about 160 lines/s capacity,
// the worst case here is about 70 edges/s). "overflow" counts edges lost because the ring was full.
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <cstddef>
#include <cstdint>

#include "pulse_probe_math.h"
#include "pulse_probe_replay.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace {

using namespace xbike::app::probe;

constexpr std::size_t kRing = 512;
constexpr unsigned kPhaseSeconds = 60;  // long enough for the board to lock on a heartbeat
constexpr unsigned kRunMs = 100;
constexpr unsigned kRunsPerSecond = 1000 / kRunMs;
constexpr unsigned kMaxLinesPerRun = 16;
constexpr int kPhaseCount = 3;

const gpio_dt_spec kOut = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_pulse_probe), out_gpios);
const gpio_dt_spec kEn = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_pulse_probe), en_gpios);

struct Edge {
	std::int64_t ticks;
	std::uint8_t level;
	std::uint8_t pin;  // 0 = O (D6), 1 = E (D7)
};

constexpr bool kListen = IS_ENABLED(CONFIG_XBIKE_PULSE_PROBE_LISTEN);
constexpr bool kListenPullup = IS_ENABLED(CONFIG_XBIKE_PULSE_PROBE_LISTEN_PULLUP);
constexpr bool kReplay = IS_ENABLED(CONFIG_XBIKE_PULSE_PROBE_E_REPLAY);

Edge g_ring[kRing];
volatile std::uint32_t g_head;  // written by the ISR only
volatile std::uint32_t g_tail;  // written by the work item only
volatile std::uint32_t g_overflow;
gpio_callback g_cb;
gpio_callback g_cb_en;

k_work_delayable g_work;
PhaseAccumulator g_acc;
int g_phase;  // index of the phase running, counted from 0 over the whole run
unsigned g_tick;
unsigned g_sub;  // 100 ms run within the second

k_timer g_replay_timer;
std::int64_t g_replay_t0;               // tick of replay time 0
std::uint32_t g_replay_idx;             // next event to apply (timer callback only)
volatile std::uint32_t g_replay_burst;  // last burst number started (kReplayBursts + 1 = holding)
std::uint32_t g_replay_logged;          // work item only

const char *phase_name(int phase)
{
	// Measured 2026-11-29: the board only produces output while E is HIGH (E is an active-high enable), so
	// every phase now drives E HIGH; phases only split the summaries into 60 s blocks.
	(void)phase;
	return kListen ? "listen: E and O are inputs" : kReplay ? "E: replay of the start-up pattern" : "E: driven HIGH";
}

std::uint32_t ticks_to_ms(std::int64_t ticks)
{
	return static_cast<std::uint32_t>(k_ticks_to_ms_floor64(static_cast<std::uint64_t>(ticks)));
}

void record(const gpio_dt_spec &spec, std::uint8_t pin)
{
	// Two producers can run (the O edge ISR and the E replay timer callback): keep the push atomic.
	const unsigned key = irq_lock();
	const std::int64_t now = k_uptime_ticks();
	const std::uint8_t level = gpio_pin_get_raw(spec.port, spec.pin) > 0 ? 1 : 0;
	const std::uint32_t head = g_head;
	if (head - g_tail >= kRing) {
		g_overflow = g_overflow + 1;
	} else {
		g_ring[head % kRing] = {now, level, pin};
		__asm volatile("" ::: "memory");
		g_head = head + 1;
	}
	irq_unlock(key);
}

void edge_isr(const device *, gpio_callback *, std::uint32_t)
{
	record(kOut, 0);
}

void edge_isr_en(const device *, gpio_callback *, std::uint32_t)
{
	record(kEn, 1);
}

void e_input()
{
	(void)gpio_pin_configure_dt(&kEn, GPIO_INPUT);
}

void e_drive(bool high)
{
	// Output with the input buffer connected, so the level read back is the real pin level.
	(void)gpio_pin_configure_dt(&kEn, GPIO_INPUT | GPIO_OUTPUT | (high ? GPIO_OUTPUT_INIT_HIGH : GPIO_OUTPUT_INIT_LOW));
}

void log_stats(const char *what, const Stats &s)
{
	LOG_INF("probe:   %s(n/min/med/max)=%u/%u/%u/%u", what, s.count, s.min, s.median, s.max);
}

void drain()
{
	const std::uint32_t head = g_head;
	std::uint32_t tail = g_tail;
	unsigned lines = 0;
	while (tail != head && lines < kMaxLinesPerRun) {
		const Edge e = g_ring[tail % kRing];
		tail++;
		lines++;
		const std::uint32_t t = ticks_to_ms(e.ticks);
		const std::uint32_t ticks = static_cast<std::uint32_t>(e.ticks);
		if (e.pin == 1) {
			LOG_INF("epin: t=%u level=%u ticks=%u", t, e.level, ticks);
			continue;
		}
		const std::int64_t dt = g_acc.on_edge(t, e.level != 0);
		if (dt < 0) {
			LOG_INF("pulse: t=%u level=%u dt_prev_same_edge=na ticks=%u", t, e.level, ticks);
		} else {
			LOG_INF("pulse: t=%u level=%u dt_prev_same_edge=%u ticks=%u", t, e.level,
				static_cast<std::uint32_t>(dt), ticks);
		}
	}
	g_tail = tail;
}

void replay_timer_fn(k_timer *)
{
	const ReplayEvent ev = replay_event(g_replay_idx);
	(void)gpio_pin_set_raw(kEn.port, kEn.pin, ev.level ? 1 : 0);
	record(kEn, 1);
	if (ev.first_of_burst) {
		g_replay_burst = ev.burst;
	}
	g_replay_idx++;
	if (g_replay_idx < kReplayEventCount) {
		const ReplayEvent next = replay_event(g_replay_idx);
		k_timer_start(&g_replay_timer,
			      K_TIMEOUT_ABS_TICKS(g_replay_t0 + k_ms_to_ticks_ceil64(next.at_ms)), K_NO_WAIT);
	}
}

void replay_start()
{
	e_drive(false);
	g_replay_idx = 0;
	g_replay_burst = 0;
	g_replay_logged = 0;
	// Replay time 0 is 2 ms from now, so the first rise is a scheduled edge like all the others.
	g_replay_t0 = k_uptime_ticks() + k_ms_to_ticks_ceil64(2);
	k_timer_start(&g_replay_timer, K_TIMEOUT_ABS_TICKS(g_replay_t0), K_NO_WAIT);
	LOG_INF("probe: E replay start, E low");
}

void replay_log()
{
	while (g_replay_logged < g_replay_burst) {
		g_replay_logged++;
		if (g_replay_logged <= kReplayBursts) {
			LOG_INF("probe: E replay burst %u/%u", g_replay_logged, kReplayBursts);
		} else {
			LOG_INF("probe: E replay done, E held high");
		}
	}
}

void log_summary()
{
	const Summary s = g_acc.summary();
	LOG_INF("probe: phase=%d summary rises=%u falls=%u bpm_if_rise=%u bpm_if_fall=%u overflow=%u",
		g_phase, s.rises, s.falls, s.bpm_rise, s.bpm_fall, g_overflow);
	log_stats("high_ms", s.high);
	log_stats("low_ms", s.low);
	log_stats("rise_dt_ms", s.rise_dt);
	log_stats("fall_dt_ms", s.fall_dt);
}

void work_fn(k_work *)
{
	drain();
	if (kReplay) {
		replay_log();
	}
	if (g_sub == 0) {
		const std::uint32_t now_ms = ticks_to_ms(k_uptime_ticks());
		if (g_tick >= kPhaseSeconds) {
			log_summary();
			g_phase++;
			g_tick = 0;
			g_acc.reset();
		}
		// The replay runs once, in phase 0; later phases leave E alone.
		const bool drives_e = !kListen && (!kReplay || g_phase == 0);
		if (g_tick == 0) {
			LOG_INF("probe: phase=%d \"%s\" start t=%u", g_phase, phase_name(g_phase), now_ms);
			if (drives_e) {
				e_input();  // every phase starts as an input: never HIGH <-> LOW directly
			}
		} else if (g_tick == 1 && drives_e) {
			if (kReplay) {
				replay_start();
			} else {
				e_drive(true);
			}
		}
		LOG_INF("probe: phase=%d t=%u E=%d O=%d", g_phase, now_ms, gpio_pin_get_raw(kEn.port, kEn.pin),
			gpio_pin_get_raw(kOut.port, kOut.pin));
		g_tick++;
	}
	g_sub = (g_sub + 1) % kRunsPerSecond;
	k_work_reschedule(&g_work, K_MSEC(kRunMs));
}

int pulse_probe_init()
{
	if (!gpio_is_ready_dt(&kOut) || !gpio_is_ready_dt(&kEn)) {
		LOG_ERR("probe: gpio not ready");
		return 0;
	}
	e_input();
	// Pull-up: with no pull O read a constant 0 on hardware (2026-11-29); the output is probably an open
	// collector that the console's input pulled up. Listen mode (the console powers the board) uses no
	// pull unless CONFIG_XBIKE_PULSE_PROBE_LISTEN_PULLUP is set.
	gpio_pin_configure_dt(&kOut, GPIO_INPUT | ((!kListen || kListenPullup) ? GPIO_PULL_UP : 0));
	gpio_init_callback(&g_cb, edge_isr, BIT(kOut.pin));
	gpio_add_callback(kOut.port, &g_cb);
	gpio_pin_interrupt_configure_dt(&kOut, GPIO_INT_EDGE_BOTH);
	if (kListen) {
		gpio_init_callback(&g_cb_en, edge_isr_en, BIT(kEn.pin));
		gpio_add_callback(kEn.port, &g_cb_en);
		gpio_pin_interrupt_configure_dt(&kEn, GPIO_INT_EDGE_BOTH);
	}
	k_timer_init(&g_replay_timer, replay_timer_fn, nullptr);
	k_work_init_delayable(&g_work, work_fn);
	k_work_schedule(&g_work, K_MSEC(kRunMs));
	LOG_INF("probe: started, O=D6 (P1.11) E=D7 (P1.12), phases of %u s, %s", kPhaseSeconds,
		kListen ? (kListenPullup ? "LISTEN only (E not driven), O internal pull-up"
					  : "LISTEN only (E not driven), O no pull")
			: kReplay ? "E replay: 30 bursts of 12 x 10 ms, then E held high" : "E driven HIGH");
	return 0;
}

}  // namespace

SYS_INIT(pulse_probe_init, APPLICATION, 90);
