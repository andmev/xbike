#include "xbike/power_model.h"

#include <power_table.h>

#include <limits>

namespace xbike {

namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kRadPerSecPerRpm = 2.0f * kPi / 60.0f;
}  // namespace

float power_watts_f(std::uint8_t level, float cadence_rpm) {
  if (level < 1 || level > kNumLevels) return 0.0f;
  // `!(x > 0)` also rejects NaN; infinity is rejected explicitly (not clamped).
  if (!(cadence_rpm > 0.0f) || cadence_rpm > std::numeric_limits<float>::max()) return 0.0f;
  if (cadence_rpm > kMaxModelCadenceRpm) cadence_rpm = kMaxModelCadenceRpm;

  const LevelParams& p = kLevels[static_cast<std::size_t>(level - 1)];
  const float w = cadence_rpm * kRadPerSecPerRpm;
  const float r = w / kWcRadS;
  const float g = w / (1.0f + r * r);
  return kInertiaKgM2 * (p.a + p.b * g) * w;
}

std::uint16_t power_watts(std::uint8_t level, float cadence_rpm) {
  // Bounded by the 130 rpm clamp (well under 1000 W), so the conversion cannot overflow.
  // power_watts_f() is never negative, where +0.5 and a cast round like lround(); a libm call on the
  // target would buy nothing.
  // NOLINTNEXTLINE(bugprone-incorrect-roundings)
  return static_cast<std::uint16_t>(power_watts_f(level, cadence_rpm) + 0.5f);
}

}  // namespace xbike
