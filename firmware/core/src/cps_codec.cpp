#include "xbike/cps_codec.h"

namespace xbike {

std::int16_t clamp_power_w(std::int32_t power_w) {
  if (power_w < 0) {
    return 0;
  }
  if (power_w > kCpsMaxPowerW) {
    return static_cast<std::int16_t>(kCpsMaxPowerW);
  }
  return static_cast<std::int16_t>(power_w);
}

std::array<std::uint8_t, kCpsMeasurementSize> encode_cps_measurement(std::int32_t power_w,
                                                                     std::uint16_t crank_revs,
                                                                     std::uint16_t crank_event_time) {
  // Clamped value is non-negative, so the u16 reinterpretation is exact.
  const auto power = static_cast<std::uint16_t>(clamp_power_w(power_w));
  return {static_cast<std::uint8_t>(kCpsFlagsCrankData & 0xFFu),
          static_cast<std::uint8_t>(kCpsFlagsCrankData >> 8),
          static_cast<std::uint8_t>(power & 0xFFu),
          static_cast<std::uint8_t>(power >> 8),
          static_cast<std::uint8_t>(crank_revs & 0xFFu),
          static_cast<std::uint8_t>(crank_revs >> 8),
          static_cast<std::uint8_t>(crank_event_time & 0xFFu),
          static_cast<std::uint8_t>(crank_event_time >> 8)};
}

std::array<std::uint8_t, kCpsFeatureSize> encode_cps_feature() {
  return {static_cast<std::uint8_t>(kCpsFeatureCrankData & 0xFFu),
          static_cast<std::uint8_t>((kCpsFeatureCrankData >> 8) & 0xFFu),
          static_cast<std::uint8_t>((kCpsFeatureCrankData >> 16) & 0xFFu),
          static_cast<std::uint8_t>(kCpsFeatureCrankData >> 24)};
}

}  // namespace xbike
