#include "xbike/csc_codec.h"

namespace xbike {

std::array<std::uint8_t, kCscMeasurementSize> encode_csc_measurement(std::uint16_t crank_revs,
                                                                     std::uint16_t crank_event_time) {
  return {kCscFlagsCrankOnly,
          static_cast<std::uint8_t>(crank_revs & 0xFFu),
          static_cast<std::uint8_t>(crank_revs >> 8),
          static_cast<std::uint8_t>(crank_event_time & 0xFFu),
          static_cast<std::uint8_t>(crank_event_time >> 8)};
}

std::array<std::uint8_t, kCscFeatureSize> encode_csc_feature() {
  return {static_cast<std::uint8_t>(kCscFeatureCrankOnly & 0xFFu),
          static_cast<std::uint8_t>(kCscFeatureCrankOnly >> 8)};
}

}  // namespace xbike
