#pragma once
// Battery: raw millivolt samples in, stable state out (median filter, percent, hysteresis).
#include <cstddef>
#include <cstdint>

namespace xbike {

enum class BatteryState : std::uint8_t {
  OK,               // >= 3.50 V (or charging)
  WARNING,          // < 3.50 V: tell the user
  NO_FLASH_WRITES,  // < 3.40 V: flash writes forbidden (nRF52840 erratum 242 hazard)
  LOW_BATTERY,      // < 3.30 V: device should shut down
};

constexpr std::uint16_t kBatteryWarningMv = 3500;
constexpr std::uint16_t kBatteryNoFlashMv = 3400;
constexpr std::uint16_t kBatteryLowMv = 3300;
// Going back up past a threshold requires threshold + this margin (prevents flicker).
constexpr std::uint16_t kBatteryHysteresisMv = 50;
// While charging, 100 % is only reported at or above this filtered voltage.
constexpr std::uint16_t kBatteryChargingFullMv = 4150;
constexpr std::uint16_t kBatteryMaxValidMv = 5000;  // above this a sample is a glitch
constexpr std::size_t kBatteryWindow = 5;

struct BatteryPoint {
  std::uint16_t millivolts;
  std::uint8_t percent;
};

// GENERIC single-cell LiPo open-circuit curve (flat middle). To be refined from the real
// discharge log later. Must be strictly increasing in millivolts and non-decreasing in percent.
constexpr BatteryPoint kBatteryTable[] = {
    {3300, 0},  {3500, 5},  {3600, 10}, {3700, 20}, {3750, 30}, {3800, 40}, {3850, 55},
    {3900, 65}, {3950, 75}, {4000, 82}, {4100, 92}, {4150, 97}, {4200, 100},
};
constexpr std::size_t kBatteryTableSize = sizeof(kBatteryTable) / sizeof(kBatteryTable[0]);

class Battery {
 public:
  // Samples of 0 mV or above kBatteryMaxValidMv are ignored and counted.
  void on_sample(std::uint16_t millivolts, bool charging);

  BatteryState state() const;  // always OK while charging
  // False before the first valid sample. While charging: filtered >= 3.40 V + margin.
  bool flash_writes_allowed() const;
  bool should_shut_down() const;  // LOW_BATTERY and not charging
  int percent() const;            // 0..100
  std::uint16_t millivolts() const { return filtered_; }  // median of last <= 5 samples
  bool is_charging() const { return charging_; }
  std::uint32_t invalid_samples() const { return invalid_; }

  static int percent_from_millivolts(std::uint16_t millivolts);
  // False below 3.30 V: the app measures once before starting the radio and powers off.
  static bool boot_voltage_ok(std::uint16_t millivolts) { return millivolts >= kBatteryLowMv; }

 private:
  std::uint16_t window_[kBatteryWindow] = {};
  std::size_t count_ = 0;
  std::size_t head_ = 0;
  std::uint16_t filtered_ = 0;
  BatteryState level_ = BatteryState::OK;  // latched, with hysteresis; tracked while charging
  bool charging_ = false;
  std::uint32_t invalid_ = 0;
};

}  // namespace xbike
