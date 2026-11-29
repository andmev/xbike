// Pulse probe E-pattern replay schedule: pulse_probe_replay.h.
#include "pulse_probe_replay.h"

#include "third_party/doctest.h"

using namespace xbike::app::probe;

TEST_CASE("pulse probe replay: first burst is 12 pulses of 10 ms high, 10 ms low")
{
	for (std::uint32_t p = 0; p < 12; p++) {
		const ReplayEvent r = replay_event(2 * p);
		const ReplayEvent f = replay_event(2 * p + 1);
		CHECK(r.level);
		CHECK_FALSE(f.level);
		CHECK(r.at_ms == p * 20);
		CHECK(f.at_ms == p * 20 + 10);
		CHECK(r.burst == 1);
	}
	CHECK(replay_event(0).first_of_burst);
	CHECK_FALSE(replay_event(1).first_of_burst);
	CHECK_FALSE(replay_event(2).first_of_burst);
	CHECK(replay_event(23).at_ms == 230);  // last fall: E low from 230 ms to the next burst at 1000 ms
}

TEST_CASE("pulse probe replay: one burst per second, then E held high")
{
	CHECK(replay_event(24).at_ms == 1000);
	CHECK(replay_event(24).burst == 2);
	CHECK(replay_event(24).first_of_burst);
	const ReplayEvent last_fall = replay_event(kReplayEventCount - 2);
	CHECK_FALSE(last_fall.level);
	CHECK(last_fall.burst == 30);
	CHECK(last_fall.at_ms == 29 * 1000 + 230);
	const ReplayEvent hold = replay_event(kReplayEventCount - 1);
	CHECK(hold.level);
	CHECK(hold.at_ms == 30000);
	CHECK(hold.burst == 31);
	CHECK(replay_event(kReplayEventCount + 5).at_ms == 30000);  // out of range: stays at the hold
}

TEST_CASE("pulse probe replay: times strictly increase and levels alternate")
{
	for (std::uint32_t i = 1; i < kReplayEventCount; i++) {
		const ReplayEvent a = replay_event(i - 1);
		const ReplayEvent b = replay_event(i);
		CHECK(b.at_ms > a.at_ms);
		if (i < kReplayEventCount - 1) {
			CHECK(a.level != b.level);
		}
	}
}
