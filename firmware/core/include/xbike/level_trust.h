#pragma once
// Level trust (docs/firmware-architecture.md 5.3): how much the firmware trusts the resistance
// level the rider set with the buttons (or, on the optional track, in Home). Watts are only sent
// while the level is trusted.
// Standalone: only ticks.h is shared with other modules; the integration layer adapts inputs.
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

enum class TrustState : std::uint8_t {
  // DECISION: no longer entered by LevelTrust (owner, 2026-12-02: no stored level means level 1,
  // ASSUMED). Kept only because UiStatus defaults to it before the first status and the screen
  // renderer still draws "--" for level 0; removing it would ripple through ui_model and the renderer.
  NO_LEVEL,
  ASSUMED,   // level set by the rider (or restored from flash): watts allowed
  VERIFIED,  // recent coasts agree with the level: watts allowed
  CONFLICT,  // coasts / plausibility contradict the level: no watts until the rider sets or confirms it
};

enum class LevelSource : std::uint8_t {
  Rider = 0,     // a rider decision: a button step or confirmation, or a level written in Home
  Device = 1,    // our own write-back echoing from Home: never a rider decision
  Home = Rider,  // the optional Home track's name for the same rider decision
};

// Coast verdict as level_trust sees it; app_core maps coast.h CoastResult onto it.
enum class TrustCoastKind : std::uint8_t { NoEstimate, Estimate, HeavyOnly, LightOnly };

enum class ConflictReason : std::uint8_t { None, Coast, Plausibility };

constexpr std::uint8_t kMinLevel = 1;
constexpr std::uint8_t kMaxLevel = 16;
constexpr std::uint8_t kDefaultLevel = 1;  // no stored level: level 1, ASSUMED (owner, 2026-12-02)

struct LevelTrustConfig {
  std::uint8_t agree_tolerance = 2;            // |estimate - level| <= this agrees; larger disagrees
  std::uint8_t agreements_to_verify = 2;       // consecutive agreements: ASSUMED -> VERIFIED
  std::uint8_t disagreements_to_conflict = 2;  // consecutive disagreements: -> CONFLICT
  std::uint8_t heavy_min_level = 12;           // level >= this counts as "heavy"
  std::uint8_t light_max_level = 8;            // level <= this counts as "clearly light"
  std::uint16_t plausibility_watts = 500;      // power strictly above this is implausible (plan 9)
  std::uint32_t plausibility_seconds = 30;     // ... when sustained for longer than this
  std::uint32_t max_sample_gap_seconds = 5;    // a longer gap between samples restarts the timer
  bool shadow_mode = true;                     // coast disagreements are counted, not acted on
};

// Edge-triggered result of one call: true only when the value changed in that call.
struct TrustChange {
  bool state_changed = false;
  bool level_changed = false;
};

class LevelTrust {
 public:
  explicit LevelTrust(const LevelTrustConfig& cfg = LevelTrustConfig{});

  // restored_level: 1..16 from flash, anything else (0) = none: the level is then kDefaultLevel (ASSUMED).
  TrustChange on_boot(std::uint8_t restored_level);
  // Invalid levels (outside 1..16) and Device-sourced writes are ignored entirely.
  // EXTENSION POINT (auto-correction, later task): a Device write that carries a corrected
  // level will need handling here; today it is deliberately a no-op so there is no feedback loop.
  TrustChange on_level_set(std::uint8_t level, LevelSource source, std::uint64_t ticks);
  TrustChange on_coast_result(TrustCoastKind kind, std::uint8_t estimated_level, std::uint64_t ticks);
  TrustChange on_power_sample(std::uint16_t watts, std::uint64_t ticks);

  TrustState state() const { return state_; }
  std::uint8_t level() const { return level_; }  // always 1..16
  bool watts_allowed() const { return state_ == TrustState::ASSUMED || state_ == TrustState::VERIFIED; }
  // Shadow mode only: the current disagreement streak is long enough that CONFLICT would be entered.
  bool would_conflict() const { return would_conflict_; }

  // Journal counters (cumulative since construction; not cleared by level changes).
  std::uint32_t agreements() const { return agreements_; }
  std::uint32_t disagreements() const { return disagreements_; }
  std::uint32_t conflicts_entered() const { return conflicts_entered_; }
  std::uint32_t shadow_conflicts() const { return shadow_conflicts_; }  // would-conflict edges
  ConflictReason last_conflict_reason() const { return last_reason_; }

 private:
  enum class Verdict : std::uint8_t { Neutral, Agree, Disagree };
  Verdict judge(TrustCoastKind kind, std::uint8_t estimated) const;
  void clear_streaks();
  void enter_conflict(ConflictReason reason);

  LevelTrustConfig cfg_;
  TrustState state_ = TrustState::ASSUMED;
  std::uint8_t level_ = kDefaultLevel;
  std::uint32_t agree_streak_ = 0;
  std::uint32_t disagree_streak_ = 0;
  bool would_conflict_ = false;
  bool over_active_ = false;
  std::uint64_t over_start_ = 0;
  std::uint64_t over_last_ = 0;
  std::uint32_t agreements_ = 0;
  std::uint32_t disagreements_ = 0;
  std::uint32_t conflicts_entered_ = 0;
  std::uint32_t shadow_conflicts_ = 0;
  ConflictReason last_reason_ = ConflictReason::None;
};

}  // namespace xbike
