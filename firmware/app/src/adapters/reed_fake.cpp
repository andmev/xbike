// Adapter `reed`, bench variant: a scripted fake reed switch, linked INSTEAD of reed_gpio.cpp when
// CONFIG_XBIKE_BENCH_FAKE_REED=y (the "bench" build; Kconfig.xbike and CMakeLists.txt make it
// impossible in a release image). It posts ReedEdge events exactly like the real ISR path does
// (EventQueue::post_from_isr from a timer expiry, logical contact state `closed`), so the whole
// chain above it (core debounce, cadence, activity, advertising) runs for real on a board with
// nothing wired to the reed pin.
//
// Script, repeating forever (one pulse per crank revolution, closed for 20 ms, open for the rest):
//     20 s idle | 60 s at 60 rpm | 60 s at 90 rpm | 15 s stop (coast gap) | 120 s at 80 rpm | 30 s idle
//   = 305 s per cycle, 60 + 90 + 160 = 310 pulses (310 revolutions at CONFIG_XBIKE_PULSES_PER_REV 1).
// The closing idle joins the opening one of the next cycle: 50 s without pulses between cycles.
//
// Timing: one k_timer, always started with an ABSOLUTE tick deadline computed from the start of the
// phase, so rounding never accumulates; each event carries its scheduled tick as its timestamp.
// Pulse n of a phase at `rpm` closes at phase_start + n * 60 * 32768 / rpm (integer ticks).
#include "reed.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <cstddef>
#include <cstdint>

#include <xbike/app_events.h>
#include <xbike/ticks.h>

#include "../event_queue.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

struct Phase {
	const char *name;
	std::uint32_t rpm;  // 0 = no pulses
	std::uint32_t seconds;
};

constexpr Phase kScript[] = {
	{"idle", 0, 20},
	{"pedalling 60 rpm", 60, 60},
	{"pedalling 90 rpm", 90, 60},
	{"stop (coast gap)", 0, 15},
	{"pedalling 80 rpm", 80, 120},
	{"idle", 0, 30},
};
constexpr std::size_t kPhases = sizeof(kScript) / sizeof(kScript[0]);
constexpr std::uint64_t kClosedTicks = 20ULL * kTicksPerSecond / 1000;  // contact closed for 20 ms

enum class Next : std::uint8_t { Close, Open, PhaseEnd };

void on_timer(k_timer *);
K_TIMER_DEFINE(g_timer, on_timer, nullptr);

EventQueue *g_events = nullptr;
std::size_t g_phase = 0;
std::uint32_t g_pulse = 0;        // pulses closed so far in this phase
std::uint64_t g_phase_start = 0;  // absolute ticks
std::uint64_t g_due = 0;          // absolute ticks of the next action
Next g_next = Next::PhaseEnd;

void schedule(std::uint64_t due, Next what)
{
	g_due = due;
	g_next = what;
	k_timer_start(&g_timer, K_TIMEOUT_ABS_TICKS(static_cast<int64_t>(due)), K_NO_WAIT);
}

// The next pulse of the current phase, or the end of the phase.
void schedule_pulse_or_end()
{
	const Phase &p = kScript[g_phase];
	if (p.rpm != 0 && g_pulse * 60ULL < static_cast<std::uint64_t>(p.seconds) * p.rpm) {
		schedule(g_phase_start + g_pulse * 60ULL * kTicksPerSecond / p.rpm, Next::Close);
	} else {
		schedule(g_phase_start + static_cast<std::uint64_t>(p.seconds) * kTicksPerSecond,
			 Next::PhaseEnd);
	}
}

void enter_phase()
{
	g_pulse = 0;
	LOG_INF("reed fake: phase %s for %u s", kScript[g_phase].name,
		static_cast<unsigned>(kScript[g_phase].seconds));
	schedule_pulse_or_end();
}

// Timer expiry: ISR context, like the GPIO interrupt it stands in for.
void on_timer(k_timer *)
{
	switch (g_next) {
	case Next::Close:
		g_events->post_from_isr(Event::of(g_due, ReedEdge{true}));
		schedule(g_due + kClosedTicks, Next::Open);
		break;
	case Next::Open:
		g_events->post_from_isr(Event::of(g_due, ReedEdge{false}));
		++g_pulse;
		schedule_pulse_or_end();
		break;
	case Next::PhaseEnd:
		g_phase_start += static_cast<std::uint64_t>(kScript[g_phase].seconds) * kTicksPerSecond;
		g_phase = (g_phase + 1) % kPhases;
		enter_phase();
		break;
	}
}

class FakeReed final : public Reed {
 public:
	int init(EventQueue &events) override
	{
		g_events = &events;
		g_phase = 0;
		g_phase_start = now_ticks();
		LOG_WRN("reed fake: BENCH BUILD, scripted pulses, the reed pin is not read");
		enter_phase();
		return 0;
	}
};

} // namespace

Reed &reed_adapter()
{
	static FakeReed adapter;
	return adapter;
}

} // namespace xbike::app
