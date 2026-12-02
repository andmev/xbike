#include "xbike/level_trust.h"

namespace xbike {

namespace {
bool valid_level(std::uint8_t level) { return level >= kMinLevel && level <= kMaxLevel; }
}  // namespace

LevelTrust::LevelTrust(const LevelTrustConfig& cfg) : cfg_(cfg) {}

void LevelTrust::clear_streaks() {
  agree_streak_ = 0;
  disagree_streak_ = 0;
  would_conflict_ = false;
  over_active_ = false;
}

void LevelTrust::enter_conflict(ConflictReason reason) {
  state_ = TrustState::CONFLICT;
  last_reason_ = reason;
  ++conflicts_entered_;
  clear_streaks();
}

TrustChange LevelTrust::on_boot(std::uint8_t restored_level) {
  const TrustState old_state = state_;
  const std::uint8_t old_level = level_;
  clear_streaks();
  if (valid_level(restored_level)) {
    level_ = restored_level;
    state_ = TrustState::ASSUMED;
  } else {
    level_ = kDefaultLevel;  // owner, 2026-12-02: not set means level 1
    state_ = TrustState::ASSUMED;
  }
  return {state_ != old_state, level_ != old_level};
}

TrustChange LevelTrust::on_level_set(std::uint8_t level, LevelSource source, std::uint64_t /*ticks*/) {
  // Our own write-back echoing from Home is not a rider decision (no feedback loop).
  // EXTENSION POINT (auto-correction, later task): handle Device-sourced corrections here.
  if (source != LevelSource::Rider || !valid_level(level)) return {};
  const TrustChange change{state_ != TrustState::ASSUMED, level_ != level};
  level_ = level;
  state_ = TrustState::ASSUMED;
  clear_streaks();
  return change;
}

LevelTrust::Verdict LevelTrust::judge(TrustCoastKind kind, std::uint8_t estimated) const {
  switch (kind) {
    case TrustCoastKind::Estimate: {
      const int diff = estimated > level_ ? estimated - level_ : level_ - estimated;
      return diff <= cfg_.agree_tolerance ? Verdict::Agree : Verdict::Disagree;
    }
    case TrustCoastKind::HeavyOnly:
      if (level_ >= cfg_.heavy_min_level) return Verdict::Agree;
      if (level_ <= cfg_.light_max_level) return Verdict::Disagree;
      return Verdict::Neutral;
    case TrustCoastKind::LightOnly:
      return level_ >= cfg_.heavy_min_level ? Verdict::Disagree : Verdict::Neutral;
    case TrustCoastKind::NoEstimate:
      break;
  }
  return Verdict::Neutral;
}

TrustChange LevelTrust::on_coast_result(TrustCoastKind kind, std::uint8_t estimated_level, std::uint64_t /*ticks*/) {
  if (!watts_allowed()) return {};  // no level, or already in CONFLICT (only a rider level set leaves it)
  const Verdict verdict = judge(kind, estimated_level);
  if (verdict == Verdict::Neutral) return {};  // neutral results leave both streaks untouched

  TrustChange change;
  if (verdict == Verdict::Agree) {
    ++agreements_;
    ++agree_streak_;
    disagree_streak_ = 0;
    would_conflict_ = false;
    if (state_ == TrustState::ASSUMED && agree_streak_ >= cfg_.agreements_to_verify) {
      state_ = TrustState::VERIFIED;
      change.state_changed = true;
    }
    return change;
  }

  ++disagreements_;
  ++disagree_streak_;
  agree_streak_ = 0;
  if (disagree_streak_ >= cfg_.disagreements_to_conflict) {
    if (!cfg_.shadow_mode) {
      enter_conflict(ConflictReason::Coast);
      change.state_changed = true;
    } else if (!would_conflict_) {
      would_conflict_ = true;
      ++shadow_conflicts_;
    }
  }
  return change;
}

TrustChange LevelTrust::on_power_sample(std::uint16_t watts, std::uint64_t ticks) {
  if (!watts_allowed()) return {};
  if (watts <= cfg_.plausibility_watts) {
    over_active_ = false;
    return {};
  }
  const std::uint64_t max_gap = static_cast<std::uint64_t>(cfg_.max_sample_gap_seconds) * kTicksPerSecond;
  if (!over_active_ || elapsed_ticks(ticks, over_last_) > max_gap) {
    over_active_ = true;
    over_start_ = ticks;
  }
  over_last_ = ticks;
  const std::uint64_t limit = static_cast<std::uint64_t>(cfg_.plausibility_seconds) * kTicksPerSecond;
  if (elapsed_ticks(ticks, over_start_) > limit) {
    enter_conflict(ConflictReason::Plausibility);
    return {true, false};
  }
  return {};
}

}  // namespace xbike
