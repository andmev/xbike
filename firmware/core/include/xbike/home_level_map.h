#pragma once
// Mapping between Apple Home's Thermostat setpoint and the bike resistance level (1..16).
// OccupiedHeatingSetpoint is an int16 in hundredths of a degree; level = setpoint / 100.
#include <cstdint>

namespace xbike {

constexpr std::int16_t kHomeMinSetpoint = 100;   // level 1, advertised as Min/AbsMinHeatSetpointLimit
constexpr std::int16_t kHomeMaxSetpoint = 1600;  // level 16, advertised as Max/AbsMaxHeatSetpointLimit
constexpr std::uint8_t kHomeModeOff = 0;         // Matter Thermostat SystemMode
constexpr std::uint8_t kHomeModeHeat = 4;        // Matter Thermostat SystemMode

struct SetpointResult {
  std::uint8_t level;          // 1..16
  std::int16_t report_setpoint;  // level * 100
  bool write_back;             // true when the incoming value differs from report_setpoint
};

struct SystemModeResult {
  std::uint8_t report_mode;  // always Heat
  bool write_back;           // true when the requested mode was not Heat
};

// Rounds to the nearest whole level; half steps round UP (950 -> 10, 1350 -> 14).
// The value is clamped to 100..1600 first, so every int16 is safe.
SetpointResult level_from_setpoint(std::int16_t centi_degrees);

// Level outside 1..16 is clamped.
std::int16_t setpoint_from_level(std::uint8_t level);

// Home shows "current temperature" = level: same value as the setpoint.
std::int16_t local_temperature_for_level(std::uint8_t level);

// Anything but Heat (including Off) is refused: report Heat and write it back.
// Deliberately has no level input or output: a mode write never changes the level.
SystemModeResult on_system_mode_write(std::uint8_t requested_mode);

}  // namespace xbike
