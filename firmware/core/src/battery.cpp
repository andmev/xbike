#include "xbike/battery.h"

namespace xbike {

namespace {

constexpr std::uint16_t threshold_of(BatteryState s) {
  return s == BatteryState::WARNING           ? kBatteryWarningMv
         : s == BatteryState::NO_FLASH_WRITES ? kBatteryNoFlashMv
                                              : kBatteryLowMv;
}

constexpr BatteryState worse_state(BatteryState s) {
  return s == BatteryState::OK        ? BatteryState::WARNING
         : s == BatteryState::WARNING ? BatteryState::NO_FLASH_WRITES
                                      : BatteryState::LOW_BATTERY;
}

constexpr BatteryState better_state(BatteryState s) {
  return s == BatteryState::LOW_BATTERY       ? BatteryState::NO_FLASH_WRITES
         : s == BatteryState::NO_FLASH_WRITES ? BatteryState::WARNING
                                              : BatteryState::OK;
}

}  // namespace

void Battery::on_sample(std::uint16_t millivolts, bool charging) {
  if (millivolts == 0 || millivolts > kBatteryMaxValidMv) {
    ++invalid_;
    return;
  }
  window_[head_] = millivolts;
  head_ = (head_ + 1) % kBatteryWindow;
  if (count_ < kBatteryWindow) ++count_;
  charging_ = charging;

  // Insertion sort of a copy; at most five elements.
  std::uint16_t sorted[kBatteryWindow];
  for (std::size_t i = 0; i < count_; ++i) {
    std::uint16_t v = window_[i];
    std::size_t j = i;
    while (j > 0 && sorted[j - 1] > v) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v;
  }
  if (count_ % 2 == 1) {
    filtered_ = sorted[count_ / 2];
  } else {
    filtered_ = static_cast<std::uint16_t>(
        (static_cast<std::uint32_t>(sorted[count_ / 2 - 1]) + sorted[count_ / 2]) / 2);
  }

  // Recover first (needs threshold + margin), then fall (strictly below threshold).
  while (level_ != BatteryState::OK &&
         filtered_ >= threshold_of(level_) + kBatteryHysteresisMv) {
    level_ = better_state(level_);
  }
  while (level_ != BatteryState::LOW_BATTERY &&
         filtered_ < threshold_of(worse_state(level_))) {
    level_ = worse_state(level_);
  }
}

BatteryState Battery::state() const { return charging_ ? BatteryState::OK : level_; }

bool Battery::flash_writes_allowed() const {
  if (count_ == 0) return false;
  if (charging_) return filtered_ >= kBatteryNoFlashMv + kBatteryHysteresisMv;
  return level_ == BatteryState::OK || level_ == BatteryState::WARNING;
}

bool Battery::should_shut_down() const {
  return !charging_ && level_ == BatteryState::LOW_BATTERY;
}

int Battery::percent() const {
  const int p = percent_from_millivolts(filtered_);
  if (!charging_) return p;
  if (filtered_ >= kBatteryChargingFullMv) return 100;
  return p > 99 ? 99 : p;
}

int Battery::percent_from_millivolts(std::uint16_t millivolts) {
  if (millivolts <= kBatteryTable[0].millivolts) return kBatteryTable[0].percent;
  if (millivolts >= kBatteryTable[kBatteryTableSize - 1].millivolts) {
    return kBatteryTable[kBatteryTableSize - 1].percent;
  }
  std::size_t i = 1;
  while (millivolts > kBatteryTable[i].millivolts) ++i;
  const BatteryPoint lo = kBatteryTable[i - 1];
  const BatteryPoint hi = kBatteryTable[i];
  const int dv = hi.millivolts - lo.millivolts;
  const int dp = hi.percent - lo.percent;
  return lo.percent + (millivolts - lo.millivolts) * dp / dv;
}

}  // namespace xbike
