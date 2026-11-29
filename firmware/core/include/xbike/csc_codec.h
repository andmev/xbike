#pragma once
// Cycling Speed and Cadence (CSC) GATT payload encoders. Little-endian, crank data only.
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike {

// CSC Measurement flags: bit 1 = crank revolution data present, bit 0 (wheel data) clear.
constexpr std::uint8_t kCscFlagsCrankOnly = 0x02;
// CSC Feature: bit 1 = crank revolution data supported.
constexpr std::uint16_t kCscFeatureCrankOnly = 0x0002;
// Sensor Location enum value 6 = right crank (known-good baseline, research note).
constexpr std::uint8_t kCscSensorLocation = 6;

constexpr std::size_t kCscMeasurementSize = 5;
constexpr std::size_t kCscFeatureSize = 2;

// [flags u8][cumulative crank revs u16 LE][last crank event time u16 LE, 1/1024 s]
std::array<std::uint8_t, kCscMeasurementSize> encode_csc_measurement(std::uint16_t crank_revs,
                                                                     std::uint16_t crank_event_time);

// CSC Feature characteristic value (u16 LE).
std::array<std::uint8_t, kCscFeatureSize> encode_csc_feature();

}  // namespace xbike
