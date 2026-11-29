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
//
// Log lines (the debug console is the USB serial port):
//   probe: phase=<n> "<name>" start t=<ms>
//   probe: phase=<n> t=<ms> E=<0|1> O=<0|1>               once a second
//   pulse: t=<ms> level=<0|1> dt_prev_same_edge=<ms|na>    one per edge (at most 32 lines a second)
//   probe: phase=<n> summary rises=.. falls=.. high_ms(n/min/med/max)=.. low_ms(..)=..
//          rise_dt_ms(..)=.. fall_dt_ms(..)=.. bpm_if_rise=.. bpm_if_fall=.. overflow=.. unlogged=..
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <cstddef>
#include <cstdint>

#include "pulse_probe_math.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace {

using namespace xbike::app::probe;

constexpr std::size_t kRing = 256;
constexpr unsigned kPhaseSeconds = 60;  // long enough for the board to lock on a heartbeat
constexpr unsigned kMaxPulseLinesPerSecond = 32;
constexpr int kPhaseCount = 3;

const gpio_dt_spec kOut = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_pulse_probe), out_gpios);
const gpio_dt_spec kEn = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_pulse_probe), en_gpios);

struct Edge {
	std::int64_t ticks;
	std::uint8_t level;
	std::uint8_t pin;  // 0 = O (D6), 1 = E (D7)
};

constexpr bool kListen = IS_ENABLED(CONFIG_XBIKE_PULSE_PROBE_LISTEN);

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
std::uint32_t g_unlogged;

const char *phase_name(int phase)
{
	// Measured 2026-11-29: the board only produces output while E is HIGH (E is an active-high enable), so
	// every phase now drives E HIGH; phases only split the summaries into 60 s blocks.
	(void)phase;
	return kListen ? "listen: E and O are inputs" : "E: driven HIGH";
}

std::uint32_t ticks_to_ms(std::int64_t ticks)
{
	return static_cast<std::uint32_t>(k_ticks_to_ms_floor64(static_cast<std::uint64_t>(ticks)));
}

void record(const gpio_dt_spec &spec, std::uint8_t pin)
{
	const std::int64_t now = k_uptime_ticks();
	const std::uint8_t level = gpio_pin_get_raw(spec.port, spec.pin) > 0 ? 1 : 0;
	const std::uint32_t head = g_head;
	if (head - g_tail >= kRing) {
		g_overflow = g_overflow + 1;
		return;
	}
	g_ring[head % kRing] = {now, level, pin};
	__asm volatile("" ::: "memory");
	g_head = head + 1;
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
	while (tail != head) {
		const Edge e = g_ring[tail % kRing];
		tail++;
		const std::uint32_t t = ticks_to_ms(e.ticks);
		if (e.pin == 1) {
			if (lines < kMaxPulseLinesPerSecond) {
				lines++;
				LOG_INF("epin: t=%u level=%u ticks=%u", t, e.level, static_cast<std::uint32_t>(e.ticks));
			} else {
				g_unlogged++;
			}
			continue;
		}
		const std::int64_t dt = g_acc.on_edge(t, e.level != 0);
		if (lines < kMaxPulseLinesPerSecond) {
			lines++;
			if (dt < 0) {
				LOG_INF("pulse: t=%u level=%u dt_prev_same_edge=na ticks=%u", t, e.level,
					static_cast<std::uint32_t>(e.ticks));
			} else {
				LOG_INF("pulse: t=%u level=%u dt_prev_same_edge=%u ticks=%u", t, e.level,
					static_cast<std::uint32_t>(dt), static_cast<std::uint32_t>(e.ticks));
			}
		} else {
			g_unlogged++;
		}
	}
	g_tail = tail;
}

void log_summary()
{
	const Summary s = g_acc.summary();
	LOG_INF("probe: phase=%d summary rises=%u falls=%u bpm_if_rise=%u bpm_if_fall=%u overflow=%u unlogged=%u",
		g_phase, s.rises, s.falls, s.bpm_rise, s.bpm_fall, g_overflow, g_unlogged);
	log_stats("high_ms", s.high);
	log_stats("low_ms", s.low);
	log_stats("rise_dt_ms", s.rise_dt);
	log_stats("fall_dt_ms", s.fall_dt);
}

void work_fn(k_work *)
{
	const std::uint32_t now_ms = ticks_to_ms(k_uptime_ticks());
	drain();
	if (g_tick >= kPhaseSeconds) {
		log_summary();
		g_phase++;
		g_tick = 0;
		g_acc.reset();
		g_unlogged = 0;
	}
	if (g_tick == 0) {
		LOG_INF("probe: phase=%d \"%s\" start t=%u", g_phase, phase_name(g_phase), now_ms);
		if (!kListen) {
			e_input();  // every phase starts as an input: never HIGH <-> LOW directly
		}
	} else if (g_tick == 1 && !kListen) {
		e_drive(true);
	}
	LOG_INF("probe: phase=%d t=%u E=%d O=%d", g_phase, now_ms, gpio_pin_get_raw(kEn.port, kEn.pin),
		gpio_pin_get_raw(kOut.port, kOut.pin));
	g_tick++;
	k_work_reschedule(&g_work, K_SECONDS(1));
}

int pulse_probe_init()
{
	if (!gpio_is_ready_dt(&kOut) || !gpio_is_ready_dt(&kEn)) {
		LOG_ERR("probe: gpio not ready");
		return 0;
	}
	e_input();
	// Pull-up: with no pull O read a constant 0 on hardware (2026-11-29); the output is probably an open
	// collector that the console's input pulled up.
	gpio_pin_configure_dt(&kOut, GPIO_INPUT | GPIO_PULL_UP);
	gpio_init_callback(&g_cb, edge_isr, BIT(kOut.pin));
	gpio_add_callback(kOut.port, &g_cb);
	gpio_pin_interrupt_configure_dt(&kOut, GPIO_INT_EDGE_BOTH);
	if (kListen) {
		gpio_init_callback(&g_cb_en, edge_isr_en, BIT(kEn.pin));
		gpio_add_callback(kEn.port, &g_cb_en);
		gpio_pin_interrupt_configure_dt(&kEn, GPIO_INT_EDGE_BOTH);
	}
	k_work_init_delayable(&g_work, work_fn);
	k_work_schedule(&g_work, K_SECONDS(1));
	LOG_INF("probe: started, O=D6 (P1.11) E=D7 (P1.12), phases of %u s, %s", kPhaseSeconds,
		kListen ? "LISTEN only (E not driven)" : "E driven HIGH");
	return 0;
}

}  // namespace

SYS_INIT(pulse_probe_init, APPLICATION, 90);
