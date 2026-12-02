#include <cstdint>
#include <initializer_list>

#include "third_party/doctest.h"
#include "xbike/coast.h"  // both headers must coexist in one translation unit (app_core)
#include "xbike/level_trust.h"

using namespace xbike;

namespace {
constexpr std::uint64_t kSec = kTicksPerSecond;

LevelTrust make(bool shadow = false) {
  LevelTrustConfig c;
  c.shadow_mode = shadow;
  return LevelTrust(c);
}

LevelTrust with_level(std::uint8_t level, bool shadow = false) {
  LevelTrust t = make(shadow);
  t.on_level_set(level, LevelSource::Rider, 0);
  return t;
}

void est(LevelTrust& t, std::uint8_t e) { t.on_coast_result(TrustCoastKind::Estimate, e, 0); }
}  // namespace

TEST_CASE("level_trust: defaults") {
  LevelTrustConfig c;
  CHECK(c.agree_tolerance == 2);
  CHECK(c.agreements_to_verify == 2);
  CHECK(c.disagreements_to_conflict == 2);
  CHECK(c.heavy_min_level == 12);
  CHECK(c.light_max_level == 8);
  CHECK(c.plausibility_watts == 500);  // tasks/plan.md section 9 (was 350)
  CHECK(c.plausibility_seconds == 30);
  CHECK(c.max_sample_gap_seconds == 5);
  CHECK(c.shadow_mode);
  LevelTrust t;
  // Owner, 2026-12-02: a level never set is level 1, ASSUMED.
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 1);
  CHECK(t.watts_allowed());
  CHECK_FALSE(t.would_conflict());
  CHECK(t.last_conflict_reason() == ConflictReason::None);
}

TEST_CASE("level_trust: boot") {
  auto t = make();
  auto ch = t.on_boot(0);  // nothing stored: level 1, ASSUMED (owner, 2026-12-02)
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 1);
  CHECK(t.watts_allowed());
  CHECK_FALSE(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  ch = t.on_boot(9);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 9);
  CHECK(t.watts_allowed());
  CHECK_FALSE(ch.state_changed);  // ASSUMED before and after
  CHECK(ch.level_changed);
  ch = t.on_boot(0);  // back to nothing: level 1
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 1);
  CHECK_FALSE(ch.state_changed);
  CHECK(ch.level_changed);
  t.on_boot(9);
  t.on_boot(17);  // invalid restored value = none = level 1
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 1);
  // a coast-verified level is trusted less after a reset: back to ASSUMED
  est(t, 1);
  est(t, 1);
  REQUIRE(t.state() == TrustState::VERIFIED);
  ch = t.on_boot(0);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(ch.state_changed);
}

TEST_CASE("level_trust: Home level set") {
  auto t = make();
  auto ch = t.on_level_set(7, LevelSource::Rider, 5);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.level() == 7);
  CHECK(t.watts_allowed());
  CHECK_FALSE(ch.state_changed);  // a fresh device is already ASSUMED at level 1
  CHECK(ch.level_changed);
  // same level again: nothing changes
  ch = t.on_level_set(7, LevelSource::Rider, 6);
  CHECK_FALSE(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  // boundary levels
  ch = t.on_level_set(1, LevelSource::Rider, 7);
  CHECK(t.level() == 1);
  CHECK(ch.level_changed);
  t.on_level_set(16, LevelSource::Rider, 8);
  CHECK(t.level() == 16);
}

TEST_CASE("level_trust: invalid levels are ignored") {
  auto t = with_level(5);
  for (std::uint8_t bad : {std::uint8_t{0}, std::uint8_t{17}, std::uint8_t{255}}) {
    auto ch = t.on_level_set(bad, LevelSource::Rider, 1);
    CHECK_FALSE(ch.state_changed);
    CHECK_FALSE(ch.level_changed);
    CHECK(t.level() == 5);
    CHECK(t.state() == TrustState::ASSUMED);
  }
  auto n = make();
  n.on_level_set(0, LevelSource::Rider, 1);
  CHECK(n.state() == TrustState::ASSUMED);
  CHECK(n.level() == 1);
}

TEST_CASE("level_trust: the optional Home path is a rider source under its old name") {
  // Buttons and (optional track) Home writes are both rider decisions: one value, two names.
  CHECK(LevelSource::Home == LevelSource::Rider);
  auto t = make();
  CHECK(t.on_level_set(9, LevelSource::Home, 0).level_changed);
  CHECK(t.state() == TrustState::ASSUMED);
}

TEST_CASE("level_trust: Device source never loops") {
  auto t = with_level(10);
  est(t, 10);
  est(t, 10);
  REQUIRE(t.state() == TrustState::VERIFIED);
  auto ch = t.on_level_set(10, LevelSource::Device, 1);
  CHECK_FALSE(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  CHECK(t.state() == TrustState::VERIFIED);
  ch = t.on_level_set(12, LevelSource::Device, 2);  // even a different level: no-op
  CHECK_FALSE(ch.level_changed);
  CHECK(t.level() == 10);
  CHECK(t.state() == TrustState::VERIFIED);
  // does not reset counters: one disagreement, Device echo, second disagreement -> conflict
  auto u = with_level(10);
  est(u, 1);
  u.on_level_set(10, LevelSource::Device, 3);
  est(u, 1);
  CHECK(u.state() == TrustState::CONFLICT);
  // and in CONFLICT it does not leave
  u.on_level_set(10, LevelSource::Device, 4);
  CHECK(u.state() == TrustState::CONFLICT);
  // on a fresh device it does not change the default level
  auto n = make();
  n.on_level_set(10, LevelSource::Device, 4);
  CHECK(n.level() == 1);
}

TEST_CASE("level_trust: estimate agreement and verification") {
  auto t = with_level(8);
  auto ch = t.on_coast_result(TrustCoastKind::Estimate, 10, 0);  // +2 agrees
  CHECK_FALSE(ch.state_changed);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.agreements() == 1);
  ch = t.on_coast_result(TrustCoastKind::Estimate, 6, 0);  // -2 agrees
  CHECK(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  CHECK(t.state() == TrustState::VERIFIED);
  CHECK(t.watts_allowed());
  CHECK(t.agreements() == 2);
  ch = t.on_coast_result(TrustCoastKind::Estimate, 8, 0);  // stays verified
  CHECK_FALSE(ch.state_changed);
  CHECK(t.state() == TrustState::VERIFIED);
  CHECK(t.agreements() == 3);
}

TEST_CASE("level_trust: configurable thresholds") {
  LevelTrustConfig c;
  c.agree_tolerance = 1;
  c.agreements_to_verify = 3;
  c.disagreements_to_conflict = 3;
  c.shadow_mode = false;
  LevelTrust t(c);
  t.on_level_set(8, LevelSource::Rider, 0);
  est(t, 9);
  est(t, 7);
  CHECK(t.state() == TrustState::ASSUMED);
  est(t, 8);
  CHECK(t.state() == TrustState::VERIFIED);
  est(t, 10);  // diff 2 > tolerance 1: disagree
  est(t, 10);
  CHECK(t.state() == TrustState::VERIFIED);
  est(t, 10);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: a disagreement resets the agreement streak") {
  auto t = with_level(8);
  est(t, 8);
  est(t, 1);  // disagree
  est(t, 8);
  CHECK(t.state() == TrustState::ASSUMED);  // only 1 consecutive
  est(t, 8);
  CHECK(t.state() == TrustState::VERIFIED);
}

TEST_CASE("level_trust: single disagreement followed by agreement does nothing") {
  auto t = with_level(8);
  est(t, 1);
  CHECK(t.state() == TrustState::ASSUMED);
  est(t, 8);
  est(t, 1);  // streak restarted: still one
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.disagreements() == 2);
  CHECK(t.conflicts_entered() == 0);
}

TEST_CASE("level_trust: two consecutive disagreements conflict (distance exactly 3)") {
  auto t = with_level(8);
  auto ch = t.on_coast_result(TrustCoastKind::Estimate, 11, 0);  // +3
  CHECK_FALSE(ch.state_changed);
  ch = t.on_coast_result(TrustCoastKind::Estimate, 5, 0);  // -3
  CHECK(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  CHECK(t.state() == TrustState::CONFLICT);
  CHECK_FALSE(t.watts_allowed());
  CHECK(t.level() == 8);  // level is kept, just not trusted
  CHECK(t.conflicts_entered() == 1);
  CHECK(t.last_conflict_reason() == ConflictReason::Coast);
  CHECK(t.disagreements() == 2);
}

TEST_CASE("level_trust: VERIFIED falls to CONFLICT and agreement clears the streak there") {
  auto t = with_level(8);
  est(t, 8);
  est(t, 8);
  REQUIRE(t.state() == TrustState::VERIFIED);
  est(t, 1);
  CHECK(t.state() == TrustState::VERIFIED);
  est(t, 8);  // clears disagreement streak, stays verified
  est(t, 1);
  CHECK(t.state() == TrustState::VERIFIED);
  est(t, 1);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: NoEstimate is neutral") {
  auto t = with_level(8);
  est(t, 1);
  auto ch = t.on_coast_result(TrustCoastKind::NoEstimate, 0, 0);
  CHECK_FALSE(ch.state_changed);
  CHECK(t.agreements() == 0);
  CHECK(t.disagreements() == 1);
  est(t, 1);  // streak was preserved by the neutral result
  CHECK(t.state() == TrustState::CONFLICT);
  auto u = with_level(8);
  est(u, 8);
  u.on_coast_result(TrustCoastKind::NoEstimate, 0, 0);
  est(u, 8);
  CHECK(u.state() == TrustState::VERIFIED);
}

TEST_CASE("level_trust: HeavyOnly") {
  // agrees at >= 12
  auto t = with_level(12);
  t.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  t.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(t.state() == TrustState::VERIFIED);
  // level 11: neutral
  auto n = with_level(11);
  n.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(n.agreements() == 0);
  CHECK(n.disagreements() == 0);
  // level 9: neutral
  auto m = with_level(9);
  m.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(m.agreements() == 0);
  CHECK(m.disagreements() == 0);
  // disagrees at <= 8
  auto d = with_level(8);
  d.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(d.disagreements() == 1);
  d.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(d.state() == TrustState::CONFLICT);
  CHECK(d.last_conflict_reason() == ConflictReason::Coast);
}

TEST_CASE("level_trust: LightOnly") {
  auto t = with_level(12);
  t.on_coast_result(TrustCoastKind::LightOnly, 0, 0);
  CHECK(t.state() == TrustState::ASSUMED);
  t.on_coast_result(TrustCoastKind::LightOnly, 0, 0);
  CHECK(t.state() == TrustState::CONFLICT);
  // below 12: neutral, not agreement either
  auto n = with_level(11);
  n.on_coast_result(TrustCoastKind::LightOnly, 0, 0);
  n.on_coast_result(TrustCoastKind::LightOnly, 0, 0);
  CHECK(n.state() == TrustState::ASSUMED);
  CHECK(n.agreements() == 0);
  CHECK(n.disagreements() == 0);
  auto l = with_level(3);
  l.on_coast_result(TrustCoastKind::LightOnly, 0, 0);
  CHECK(l.disagreements() == 0);
}

TEST_CASE("level_trust: coast results are ignored in CONFLICT") {
  auto n = with_level(8);
  est(n, 1);
  est(n, 1);
  REQUIRE(n.state() == TrustState::CONFLICT);
  const auto agreements = n.agreements();
  const auto disagreements = n.disagreements();
  est(n, 5);
  n.on_coast_result(TrustCoastKind::HeavyOnly, 0, 0);
  CHECK(n.state() == TrustState::CONFLICT);
  CHECK(n.agreements() == agreements);
  CHECK(n.disagreements() == disagreements);
  auto c = with_level(8);
  est(c, 1);
  est(c, 1);
  REQUIRE(c.state() == TrustState::CONFLICT);
  auto ch = c.on_coast_result(TrustCoastKind::Estimate, 8, 0);  // agreement does not rescue
  CHECK_FALSE(ch.state_changed);
  est(c, 8);
  est(c, 1);
  est(c, 1);
  CHECK(c.state() == TrustState::CONFLICT);
  CHECK(c.agreements() == 0);
  CHECK(c.disagreements() == 2);
  CHECK(c.conflicts_entered() == 1);
}

TEST_CASE("level_trust: only Home level set leaves CONFLICT") {
  auto t = with_level(8);
  est(t, 1);
  est(t, 1);
  REQUIRE(t.state() == TrustState::CONFLICT);
  auto ch = t.on_level_set(8, LevelSource::Rider, 0);  // same level, still a rider decision
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.watts_allowed());
  CHECK(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  // counters were cleared: one disagreement is not enough
  est(t, 1);
  CHECK(t.state() == TrustState::ASSUMED);
}

TEST_CASE("level_trust: mid-ride level change from VERIFIED") {
  auto t = with_level(8);
  est(t, 8);
  est(t, 8);
  REQUIRE(t.state() == TrustState::VERIFIED);
  auto ch = t.on_level_set(14, LevelSource::Rider, 100 * kSec);
  CHECK(t.level() == 14);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(ch.state_changed);
  CHECK(ch.level_changed);
  CHECK(t.watts_allowed());  // watts continue immediately with the new level
  // old agreement streak was cleared: one agreement is not enough
  est(t, 14);
  CHECK(t.state() == TrustState::ASSUMED);
  // a Home change also clears a half-built disagreement streak
  est(t, 1);
  t.on_level_set(3, LevelSource::Rider, 101 * kSec);
  est(t, 9);
  CHECK(t.state() == TrustState::ASSUMED);
}

TEST_CASE("level_trust: shadow mode counts coast conflicts without acting") {
  auto t = with_level(8, true);
  est(t, 1);
  CHECK_FALSE(t.would_conflict());
  auto ch = t.on_coast_result(TrustCoastKind::Estimate, 1, 0);
  CHECK_FALSE(ch.state_changed);
  CHECK(t.state() == TrustState::ASSUMED);
  CHECK(t.watts_allowed());
  CHECK(t.would_conflict());
  CHECK(t.shadow_conflicts() == 1);
  CHECK(t.conflicts_entered() == 0);
  CHECK(t.last_conflict_reason() == ConflictReason::None);
  CHECK(t.disagreements() == 2);
  est(t, 1);  // third: still the same would-conflict episode
  CHECK(t.shadow_conflicts() == 1);
  est(t, 8);  // agreement clears the flag
  CHECK_FALSE(t.would_conflict());
  est(t, 1);
  est(t, 1);
  CHECK(t.shadow_conflicts() == 2);
  // Home change clears it
  t.on_level_set(8, LevelSource::Rider, 0);
  CHECK_FALSE(t.would_conflict());
}

TEST_CASE("level_trust: shadow mode still verifies on agreement") {
  auto t = with_level(8, true);
  est(t, 8);
  est(t, 9);
  CHECK(t.state() == TrustState::VERIFIED);
  // VERIFIED + disagreements in shadow: stays verified
  est(t, 1);
  est(t, 1);
  CHECK(t.state() == TrustState::VERIFIED);
  CHECK(t.would_conflict());
}

TEST_CASE("level_trust: plausibility cap at the duration boundary") {
  auto t = with_level(10);
  auto ch = t.on_power_sample(501, 1000);
  CHECK_FALSE(ch.state_changed);
  // 5 s steps (gap exactly 5 s is not a gap)
  for (std::uint64_t i = 1; i <= 6; ++i) ch = t.on_power_sample(501, 1000 + i * 5 * kSec);
  CHECK(t.state() == TrustState::ASSUMED);  // exactly 30 s: not longer than 30 s
  ch = t.on_power_sample(501, 1000 + 30 * kSec + 1);
  CHECK(ch.state_changed);
  CHECK_FALSE(ch.level_changed);
  CHECK(t.state() == TrustState::CONFLICT);
  CHECK_FALSE(t.watts_allowed());
  CHECK(t.last_conflict_reason() == ConflictReason::Plausibility);
  CHECK(t.conflicts_entered() == 1);
}

TEST_CASE("level_trust: plausibility with 1 Hz samples") {
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 30; ++s) t.on_power_sample(600, s * kSec);
  CHECK(t.state() == TrustState::ASSUMED);
  t.on_power_sample(600, 31 * kSec);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: power exactly at the threshold is plausible") {
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 100; ++s) t.on_power_sample(500, s * kSec);
  CHECK(t.state() == TrustState::ASSUMED);
}

TEST_CASE("level_trust: a dip resets the plausibility timer") {
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 20; ++s) t.on_power_sample(600, s * kSec);
  t.on_power_sample(500, 21 * kSec);  // dip
  for (std::uint64_t s = 22; s <= 51; ++s) t.on_power_sample(600, s * kSec);
  CHECK(t.state() == TrustState::ASSUMED);  // 22..51 = 29 s
  t.on_power_sample(600, 52 * kSec);        // 30 s exactly
  CHECK(t.state() == TrustState::ASSUMED);
  t.on_power_sample(600, 53 * kSec);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: a sample gap longer than 5 s resets the timer") {
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 20; ++s) t.on_power_sample(600, s * kSec);
  t.on_power_sample(600, 25 * kSec + 1);  // gap just over 5 s: timer restarts here
  for (std::uint64_t s = 26; s <= 55; ++s) t.on_power_sample(600, s * kSec + 1);
  CHECK(t.state() == TrustState::ASSUMED);  // 25 s + 1 tick .. 55 s + 1 tick = 30 s exactly
  t.on_power_sample(600, 56 * kSec + 1);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: a fresh device (level 1) is judged by power like any other, and not again after conflict") {
  auto n = make();
  for (std::uint64_t s = 0; s <= 60; ++s) n.on_power_sample(900, s * kSec);
  CHECK(n.state() == TrustState::CONFLICT);
  CHECK(n.conflicts_entered() == 1);
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 31; ++s) t.on_power_sample(900, s * kSec);
  REQUIRE(t.state() == TrustState::CONFLICT);
  auto ch = t.on_power_sample(900, 32 * kSec);
  CHECK_FALSE(ch.state_changed);
  CHECK(t.conflicts_entered() == 1);
  // Home level set clears the timer: needs more than 30 s again
  t.on_level_set(10, LevelSource::Rider, 33 * kSec);
  for (std::uint64_t s = 34; s <= 64; ++s) t.on_power_sample(900, s * kSec);
  CHECK(t.state() == TrustState::ASSUMED);  // 34..64 = 30 s exactly
  t.on_power_sample(900, 65 * kSec);
  CHECK(t.state() == TrustState::CONFLICT);
}

TEST_CASE("level_trust: plausibility works while VERIFIED and in shadow mode") {
  auto t = with_level(10, true);
  est(t, 10);
  est(t, 10);
  REQUIRE(t.state() == TrustState::VERIFIED);
  for (std::uint64_t s = 0; s <= 31; ++s) t.on_power_sample(1000, s * kSec);
  CHECK(t.state() == TrustState::CONFLICT);
  CHECK(t.last_conflict_reason() == ConflictReason::Plausibility);
}

TEST_CASE("level_trust: plausibility is configurable and time going backwards is safe") {
  LevelTrustConfig c;
  c.plausibility_watts = 100;
  c.plausibility_seconds = 2;
  c.max_sample_gap_seconds = 1;
  LevelTrust t(c);
  t.on_level_set(5, LevelSource::Rider, 0);
  t.on_power_sample(101, 10 * kSec);
  t.on_power_sample(101, 11 * kSec);
  t.on_power_sample(101, 12 * kSec);
  CHECK(t.state() == TrustState::ASSUMED);
  t.on_power_sample(101, 13 * kSec);
  CHECK(t.state() == TrustState::CONFLICT);
  LevelTrust u(c);
  u.on_level_set(5, LevelSource::Rider, 0);
  u.on_power_sample(101, 10 * kSec);
  u.on_power_sample(101, 5 * kSec);  // backwards: elapsed is 0, no crash, no conflict
  CHECK(u.state() == TrustState::ASSUMED);
}

TEST_CASE("level_trust: counters accumulate across level changes") {
  auto t = with_level(8);
  est(t, 8);
  est(t, 1);
  t.on_level_set(9, LevelSource::Rider, 0);
  est(t, 9);
  CHECK(t.agreements() == 2);
  CHECK(t.disagreements() == 1);
  est(t, 1);
  est(t, 1);
  CHECK(t.conflicts_entered() == 1);
  t.on_level_set(9, LevelSource::Rider, 0);
  for (std::uint64_t s = 0; s <= 31; ++s) t.on_power_sample(999, s * kSec);
  CHECK(t.conflicts_entered() == 2);
  CHECK(t.last_conflict_reason() == ConflictReason::Plausibility);
}

TEST_CASE("level_trust: 64-bit times near 2^40") {
  const std::uint64_t k40 = std::uint64_t{1} << 40;
  const std::uint64_t base = k40 - 10 * kSec;  // the run crosses 2^40
  auto t = with_level(10);
  for (std::uint64_t s = 0; s <= 30; ++s) t.on_power_sample(600, base + s * kSec);
  CHECK(t.state() == TrustState::ASSUMED);
  t.on_power_sample(600, base + 30 * kSec + 1);
  CHECK(t.state() == TrustState::CONFLICT);
  // a gap across the boundary restarts the timer; then 30 s exactly is still fine
  auto u = with_level(10);
  u.on_power_sample(600, k40 - 1);
  const std::uint64_t restart = k40 + 6 * kSec;
  for (std::uint64_t s = 0; s <= 30; ++s) u.on_power_sample(600, restart + s * kSec);
  CHECK(u.state() == TrustState::ASSUMED);
  u.on_power_sample(600, restart + 31 * kSec);
  CHECK(u.state() == TrustState::CONFLICT);
}

// Mutation campaign: a boot (or the Home factory reset, which boots the trust machine again) starts
// the coast streaks afresh, and so does entering CONFLICT (P8 while a shadow coast streak is open).
TEST_CASE("level_trust: on_boot starts the agreement and disagreement streaks afresh") {
  LevelTrust t = with_level(8);
  est(t, 8);  // one agreement of the two needed
  t.on_boot(8);
  REQUIRE(t.state() == TrustState::ASSUMED);
  est(t, 8);
  CHECK(t.state() == TrustState::ASSUMED);  // one agreement after the boot is not enough
  est(t, 8);
  CHECK(t.state() == TrustState::VERIFIED);

  LevelTrust s = with_level(8, true);
  est(s, 1);
  est(s, 1);
  REQUIRE(s.would_conflict());
  s.on_boot(8);
  CHECK_FALSE(s.would_conflict());
}

TEST_CASE("level_trust: a plausibility CONFLICT ends an open shadow coast streak") {
  LevelTrust t = with_level(8, true);
  est(t, 1);
  est(t, 1);
  REQUIRE(t.would_conflict());
  for (std::uint64_t s = 0; s <= 31; ++s) t.on_power_sample(600, s * kSec);  // P8
  REQUIRE(t.state() == TrustState::CONFLICT);
  CHECK_FALSE(t.would_conflict());
}
