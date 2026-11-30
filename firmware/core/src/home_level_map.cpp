#include "xbike/home_level_map.h"

namespace xbike {

SetpointResult level_from_setpoint(std::int16_t centi_degrees) {
  std::int32_t v = centi_degrees;
  if (v < kHomeMinSetpoint) {
    v = kHomeMinSetpoint;
  } else if (v > kHomeMaxSetpoint) {
    v = kHomeMaxSetpoint;
  }
  const std::int32_t level = (v + 50) / 100;  // half steps round up
  SetpointResult r{};
  r.level = static_cast<std::uint8_t>(level);
  r.report_setpoint = static_cast<std::int16_t>(level * 100);
  r.write_back = (centi_degrees != r.report_setpoint);
  return r;
}

std::int16_t setpoint_from_level(std::uint8_t level) {
  if (level < 1) {
    level = 1;
  } else if (level > 16) {
    level = 16;
  }
  return static_cast<std::int16_t>(level * 100);
}

std::int16_t local_temperature_for_level(std::uint8_t level) { return setpoint_from_level(level); }

SystemModeResult on_system_mode_write(std::uint8_t requested_mode) {
  SystemModeResult r{};
  r.report_mode = kHomeModeHeat;
  r.write_back = (requested_mode != kHomeModeHeat);
  return r;
}

}  // namespace xbike
