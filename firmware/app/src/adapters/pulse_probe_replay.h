// Pulse probe (bench diagnostics): the schedule of the E-pattern replay, Zephyr-free so it has host tests.
// The stock console's start-up pattern on E: 30 bursts, one burst per second; each burst is 12 pulses of
// 10 ms high + 10 ms low (240 ms), E low for the rest of the second; after the last second E goes high and
// stays high.
// Used only by pulse_probe.cpp.
#pragma once

#include <cstdint>

namespace xbike::app::probe {

constexpr std::uint32_t kReplayBursts = 30;
constexpr std::uint32_t kReplayPulsesPerBurst = 12;
constexpr std::uint32_t kReplayHighMs = 10;
constexpr std::uint32_t kReplayLowMs = 10;
constexpr std::uint32_t kReplayBurstPeriodMs = 1000;
constexpr std::uint32_t kReplayEventsPerBurst = 2 * kReplayPulsesPerBurst;
// Every rise and fall of the bursts, plus the final rise that holds E high.
constexpr std::uint32_t kReplayEventCount = kReplayBursts * kReplayEventsPerBurst + 1;

struct ReplayEvent {
	std::uint32_t at_ms;  // since the start of the replay (E is low before the first event)
	bool level;           // level E takes at that time
	std::uint32_t burst;  // 1-based burst number; kReplayBursts + 1 for the final hold
	bool first_of_burst;  // the first rise of a burst (or the final hold)
};

// Event i, 0 <= i < kReplayEventCount. Even index within a burst = rise, odd = fall.
inline ReplayEvent replay_event(std::uint32_t i)
{
	if (i >= kReplayBursts * kReplayEventsPerBurst) {
		return {kReplayBursts * kReplayBurstPeriodMs, true, kReplayBursts + 1, true};
	}
	const std::uint32_t b = i / kReplayEventsPerBurst;
	const std::uint32_t k = i % kReplayEventsPerBurst;
	const std::uint32_t pulse = k / 2;
	const bool rise = (k % 2) == 0;
	const std::uint32_t at = b * kReplayBurstPeriodMs + pulse * (kReplayHighMs + kReplayLowMs) +
				 (rise ? 0 : kReplayHighMs);
	return {at, rise, b + 1, k == 0};
}

}  // namespace xbike::app::probe
