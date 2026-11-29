#pragma once
// Cycling Power Service (CPS) GATT payload encoders. Little-endian, crank data only.
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike {

// CPS Measurement flags (u16): bit 5 = crank revolution data present.
constexpr std::uint16_t kCpsFlagsCrankData = 0x0020;
// Cycling Power Feature (u32): bit 3 = crank revolution data supported.
constexpr std::uint32_t kCpsFeatureCrankData = 0x00000008;
// Sensor Location enum value 6 = right crank (known-good baseline, research note).
constexpr std::uint8_t kCpsSensorLocation = 6;
// Largest power value representable as a non-negative sint16.
constexpr std::int32_t kCpsMaxPowerW = 32767;

constexpr std::size_t kCpsMeasurementSize = 8;
constexpr std::size_t kCpsFeatureSize = 4;

// Clamp to 0..32767 W.
std::int16_t clamp_power_w(std::int32_t power_w);

// [flags u16][power s16 W][cumulative crank revs u16][last crank event time u16, 1/1024 s], all LE.
std::array<std::uint8_t, kCpsMeasurementSize> encode_cps_measurement(std::int32_t power_w,
                                                                     std::uint16_t crank_revs,
                                                                     std::uint16_t crank_event_time);

// Cycling Power Feature characteristic value (u32 LE).
std::array<std::uint8_t, kCpsFeatureSize> encode_cps_feature();

}  // namespace xbike
