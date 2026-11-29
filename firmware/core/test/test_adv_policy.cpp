#include <cstdint>

#include "third_party/doctest.h"
#include "xbike/adv_policy.h"

using namespace xbike;

namespace {
constexpr std::uint64_t sec(std::uint64_t v) { return v * kTicksPerSecond; }
constexpr std::uint64_t kT0 = 5000;
}  // namespace

TEST_CASE("adv_policy: starts off with nothing pending") {
  AdvPolicy p;
  CHECK(p.mode() == AdvMode::Off);
  CHECK(p.interval_units() == 0);
  CHECK(p.connections() == 0);
  CHECK(p.ticks_until_deadline(kT0) == kNoDeadline);
}

TEST_CASE("adv_policy: activity start begins Fast, 20 ms") {
  AdvPolicy p;
  const AdvUpdate u = p.on_activity_started(kT0);
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
  CHECK(u.interval_units == 32);
  CHECK(!u.disconnect_all);
  CHECK(p.mode() == AdvMode::Fast);
  CHECK(p.interval_units() == 32);
  CHECK(p.ticks_until_deadline(kT0) == sec(30));
  CHECK(p.ticks_until_deadline(kT0 + sec(10)) == sec(20));
}

TEST_CASE("adv_policy: Fast for exactly 30 s, then Slow 1022.5 ms") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  CHECK(!p.poll(kT0 + sec(30) - 1).changed);
  CHECK(p.mode() == AdvMode::Fast);
  const AdvUpdate u = p.poll(kT0 + sec(30));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Slow);
  CHECK(u.interval_units == 1636);
  CHECK(p.ticks_until_deadline(kT0 + sec(30)) == kNoDeadline);
  // Slow lasts as long as activity continues.
  CHECK(!p.poll(kT0 + sec(3600)).changed);
  CHECK(p.mode() == AdvMode::Slow);
}

TEST_CASE("adv_policy: repeated identical inputs produce no repeated changes") {
  AdvPolicy p;
  CHECK(p.on_activity_started(kT0).changed);
  CHECK(!p.on_activity_started(kT0).changed);
  CHECK(!p.on_activity_started(kT0 + sec(5)).changed);
  CHECK(p.ticks_until_deadline(kT0 + sec(5)) == sec(25));  // duplicate did not restart the 30 s
  CHECK(p.poll(kT0 + sec(30)).changed);
  CHECK(!p.poll(kT0 + sec(30)).changed);
  CHECK(!p.poll(kT0 + sec(31)).changed);
}

TEST_CASE("adv_policy: connect below max keeps advertising") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  const AdvUpdate u = p.on_connected(kT0 + sec(10));
  CHECK(!u.changed);
  CHECK(p.mode() == AdvMode::Fast);
  CHECK(p.connections() == 1);
  CHECK(p.ticks_until_deadline(kT0 + sec(10)) == sec(20));  // the Fast window keeps running
  CHECK(p.poll(kT0 + sec(30)).mode == AdvMode::Slow);
}

TEST_CASE("adv_policy: max connections turns advertising off") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0 + sec(1));
  const AdvUpdate u = p.on_connected(kT0 + sec(2));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Off);
  CHECK(u.interval_units == 0);
  CHECK(!u.disconnect_all);
  CHECK(p.mode() == AdvMode::Off);
  CHECK(p.ticks_until_deadline(kT0 + sec(2)) == kNoDeadline);
  CHECK(!p.poll(kT0 + sec(100)).changed);
}

TEST_CASE("adv_policy: max connections is configurable") {
  AdvConfig c;
  c.max_connections = 1;
  AdvPolicy p(c);
  p.on_activity_started(kT0);
  CHECK(p.on_connected(kT0 + sec(1)).changed);
  CHECK(p.mode() == AdvMode::Off);
}

TEST_CASE("adv_policy: disconnect from max restarts Fast for a fresh 30 s") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.poll(kT0 + sec(30));  // Slow
  p.on_connected(kT0 + sec(40));
  p.on_connected(kT0 + sec(41));
  REQUIRE(p.mode() == AdvMode::Off);
  const AdvUpdate u = p.on_disconnected(kT0 + sec(100));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
  CHECK(u.interval_units == 32);
  CHECK(p.connections() == 1);
  CHECK(p.ticks_until_deadline(kT0 + sec(100)) == sec(30));
  CHECK(!p.poll(kT0 + sec(129)).changed);
  CHECK(p.poll(kT0 + sec(130)).mode == AdvMode::Slow);
}

TEST_CASE("adv_policy: disconnect while advertising Slow restarts Fast") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0 + sec(5));
  p.poll(kT0 + sec(30));
  REQUIRE(p.mode() == AdvMode::Slow);
  const AdvUpdate u = p.on_disconnected(kT0 + sec(60));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
  CHECK(p.connections() == 0);
}

TEST_CASE("adv_policy: disconnect while Fast restarts the window and asks to re-issue") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0 + sec(5));
  const AdvUpdate u = p.on_disconnected(kT0 + sec(10));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
  CHECK(p.ticks_until_deadline(kT0 + sec(10)) == sec(30));
}

TEST_CASE("adv_policy: disconnect while idle changes nothing") {
  AdvPolicy p;
  p.on_connected(kT0);
  CHECK(!p.on_disconnected(kT0 + sec(1)).changed);
  CHECK(p.mode() == AdvMode::Off);
  CHECK(!p.on_disconnected(kT0 + sec(2)).changed);  // extra disconnect: no underflow
  CHECK(p.connections() == 0);
}

TEST_CASE("adv_policy: connect while idle does not start advertising") {
  AdvPolicy p;
  CHECK(!p.on_connected(kT0).changed);
  CHECK(p.mode() == AdvMode::Off);
  // Activity starting with a connection already present advertises (below max).
  const AdvUpdate u = p.on_activity_started(kT0 + sec(1));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
}

TEST_CASE("adv_policy: activity starting with max connections stays off") {
  AdvPolicy p;
  p.on_connected(kT0);
  p.on_connected(kT0);
  CHECK(!p.on_activity_started(kT0 + sec(1)).changed);
  CHECK(p.mode() == AdvMode::Off);
  CHECK(p.on_disconnected(kT0 + sec(2)).mode == AdvMode::Fast);
}

TEST_CASE("adv_policy: activity stop while connected is Off plus disconnect_all, once") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0 + sec(1));
  const AdvUpdate u = p.on_activity_stopped(kT0 + sec(700));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Off);
  CHECK(u.disconnect_all);
  CHECK(p.mode() == AdvMode::Off);
  CHECK(p.ticks_until_deadline(kT0 + sec(700)) == kNoDeadline);
  const AdvUpdate again = p.on_activity_stopped(kT0 + sec(701));
  CHECK(!again.changed);
  CHECK(!again.disconnect_all);
  // The caller now drops the links; that stays quiet.
  CHECK(!p.on_disconnected(kT0 + sec(702)).changed);
  CHECK(!p.on_disconnected(kT0 + sec(702)).disconnect_all);
}

TEST_CASE("adv_policy: activity stop with no connections just stops advertising") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  const AdvUpdate u = p.on_activity_stopped(kT0 + sec(5));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Off);
  CHECK(!u.disconnect_all);
}

TEST_CASE("adv_policy: activity stop at max connections still disconnects them all") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0);
  p.on_connected(kT0);
  REQUIRE(p.mode() == AdvMode::Off);
  const AdvUpdate u = p.on_activity_stopped(kT0 + sec(600));
  CHECK(!u.changed);  // advertising was already off
  CHECK(u.disconnect_all);
}

TEST_CASE("adv_policy: activity stop with a connection made while idle disconnects once") {
  AdvPolicy p;
  p.on_connected(kT0);  // connection while idle
  const AdvUpdate u = p.on_activity_stopped(kT0 + sec(1));
  CHECK(!u.changed);
  CHECK(u.disconnect_all);
  CHECK(!p.on_activity_stopped(kT0 + sec(2)).disconnect_all);
}

TEST_CASE("adv_policy: a second workout restarts with Fast") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.poll(kT0 + sec(30));
  p.on_activity_stopped(kT0 + sec(900));
  const AdvUpdate u = p.on_activity_started(kT0 + sec(2000));
  CHECK(u.changed);
  CHECK(u.mode == AdvMode::Fast);
  CHECK(p.ticks_until_deadline(kT0 + sec(2000)) == sec(30));
}

TEST_CASE("adv_policy: custom intervals and fast duration") {
  AdvConfig c;
  c.fast_duration_ticks = sec(5);
  c.fast_interval_units = 40;
  c.slow_interval_units = 800;
  AdvPolicy p(c);
  CHECK(p.on_activity_started(kT0).interval_units == 40);
  CHECK(p.poll(kT0 + sec(5)).interval_units == 800);
}

TEST_CASE("adv_policy: 64-bit times near 2^40") {
  const std::uint64_t t0 = (1ULL << 40) - sec(10);
  AdvPolicy p;
  p.on_activity_started(t0);
  CHECK(!p.poll(t0 + sec(29)).changed);
  CHECK(p.poll(t0 + sec(30)).mode == AdvMode::Slow);
  CHECK(p.on_disconnected(t0 + sec(100)).mode == AdvMode::Fast);
  CHECK(p.ticks_until_deadline(t0 + sec(100)) == sec(30));
}

TEST_CASE("adv_policy: time going backwards never crashes or transitions") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  CHECK(!p.poll(kT0 - 100).changed);
  CHECK(p.mode() == AdvMode::Fast);
  CHECK(p.ticks_until_deadline(kT0 - 100) == sec(30) + 100);
  CHECK(!p.on_connected(kT0 - 50).changed);
  CHECK(p.on_disconnected(kT0 - 40).mode == AdvMode::Fast);
  CHECK(p.on_activity_stopped(0).mode == AdvMode::Off);
}

// ---- Mutation campaign (docs/mutation-report.md) ---------------------------------------------------

// B11: CONFIG_BT_MAX_CONN is 3, so a third link can arrive while advertising is already off.
TEST_CASE("adv_policy: a link beyond the limit changes nothing; dropping back to the limit stays Off") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0);
  REQUIRE(p.on_connected(kT0).changed);  // 2 links: Off
  REQUIRE(p.mode() == AdvMode::Off);
  CHECK_FALSE(p.on_connected(kT0).changed);  // the third: still Off, no second AdvStop
  CHECK(p.connections() == 3);
  const AdvUpdate u = p.on_disconnected(kT0 + 1);  // back to 2: still full
  CHECK_FALSE(u.changed);
  CHECK(p.mode() == AdvMode::Off);
  CHECK(p.on_disconnected(kT0 + 2).mode == AdvMode::Fast);  // 1 link: room again
}

TEST_CASE("adv_policy: DisconnectAll is asked once per set of links, again for new links or a new ride") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  p.on_connected(kT0);
  p.on_connected(kT0);
  REQUIRE(p.on_activity_stopped(kT0 + 1).disconnect_all);
  p.on_disconnected(kT0 + 2);  // one link left: the request still stands
  CHECK_FALSE(p.on_activity_stopped(kT0 + 3).disconnect_all);
  // The links stayed through a new ride: its end asks again.
  p.on_activity_started(kT0 + 4);
  CHECK(p.on_activity_stopped(kT0 + 5).disconnect_all);
  // All links gone, then a new one while idle: it is asked to go too.
  p.on_disconnected(kT0 + 6);
  REQUIRE(p.connections() == 0);
  CHECK_FALSE(p.on_activity_stopped(kT0 + 7).disconnect_all);  // nothing to drop
  p.on_connected(kT0 + 8);
  CHECK(p.on_activity_stopped(kT0 + 9).disconnect_all);
}

TEST_CASE("adv_policy: the connection count saturates at 255") {
  AdvPolicy p;
  for (int i = 0; i < 300; ++i) p.on_connected(kT0);
  CHECK(p.connections() == 255);
  p.on_disconnected(kT0);
  CHECK(p.connections() == 254);
}

TEST_CASE("adv_policy: the deadline is 0 once the Fast window is over, until poll() moves on") {
  AdvPolicy p;
  p.on_activity_started(kT0);
  CHECK(p.ticks_until_deadline(kT0 + sec(30)) == 0);
  CHECK(p.ticks_until_deadline(kT0 + sec(31)) == 0);
}
