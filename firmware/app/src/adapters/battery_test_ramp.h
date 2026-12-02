// Battery test ramp (the "batdemo" variant, CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN): the pure
// arithmetic of the fake battery drop that power_nrf.cpp applies to every reading it hands to the
// core. Zephyr-free so the host tests can run it. The core stays untouched: it only sees lower
// readings.
#pragma once

#include <cstdint>

namespace xbike::app {

// The reading lowered by ramp_mv_per_min * minutes since boot, saturating at 0 mV. Whole
// milliseconds of uptime are used, so the drop is smooth rather than stepping once a minute.
// A ramp of 0 returns the reading unchanged.
constexpr std::uint16_t ramped_battery_mv(std::uint16_t raw_mv, std::uint32_t ramp_mv_per_min,
					  std::uint64_t uptime_ms)
{
	const std::uint64_t drop = (static_cast<std::uint64_t>(ramp_mv_per_min) * uptime_ms) / 60000U;
	return drop >= raw_mv ? std::uint16_t{0} : static_cast<std::uint16_t>(raw_mv - drop);
}

} // namespace xbike::app
