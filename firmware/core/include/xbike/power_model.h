#pragma once
// Crank power from resistance level and cadence: P = I*(a_L + b_L*g(w))*w,
// g(w) = w / (1 + (w/wc)^2), w = cadence_rpm * 2*pi / 60. Single precision only.
#include <cstdint>

namespace xbike {

// Highest cadence the model was measured at; larger inputs are clamped to it.
constexpr float kMaxModelCadenceRpm = 130.0f;

// Power in watts (float). Level outside 1..16 -> 0 (the caller decides what that means).
// Cadence <= 0, NaN or infinite -> 0. Cadence above kMaxModelCadenceRpm is clamped. Never NaN.
float power_watts_f(std::uint8_t level, float cadence_rpm);

// Same, rounded to the nearest watt, saturated to the uint16_t range.
std::uint16_t power_watts(std::uint8_t level, float cadence_rpm);

}  // namespace xbike
