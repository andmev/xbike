// Connection-parameter rules of Apple's ADG R32u1 57.6: ble/conn_params.h (audit rows C3-C12).
#include <cstdint>

#include "conn_params.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;

namespace {
// ms -> 1.25 ms units (exact for multiples of 5 ms), ms -> 10 ms units.
constexpr std::uint16_t iv(unsigned ms) { return static_cast<std::uint16_t>(ms * 4 / 5); }
constexpr std::uint16_t to(unsigned ms) { return static_cast<std::uint16_t>(ms / 10); }
} // namespace

TEST_CASE("conn_params: the requested parameters satisfy every general and Watch rule")
{
    CHECK(kRequested.min_interval == iv(90));
    CHECK(kRequested.max_interval == iv(120));
    CHECK(kRequested.latency == 0);
    CHECK(kRequested.timeout == to(6000));
    CHECK(general_violations(kRequested) == 0);
    CHECK(watch_violations(kRequested) == 0);
    CHECK(apple_violations(kRequested) == 0);
}

TEST_CASE("conn_params: equality and the data length time")
{
    CHECK(kRequested == ConnParams{72, 96, 0, 600});
    CHECK_FALSE(kRequested == ConnParams{72, 84, 0, 600});
    CHECK_FALSE(kRequested == ConnParams{60, 96, 0, 600});
    CHECK_FALSE(kRequested == ConnParams{72, 96, 4, 600});
    CHECK_FALSE(kRequested == ConnParams{72, 96, 0, 700});
    CHECK(data_len_time_us(27) == 328);    // BT_GAP_DATA_TIME_DEFAULT
    CHECK(data_len_time_us(69) == 664);
    CHECK(data_len_time_us(251) == 2120);
}

TEST_CASE("conn_params: the recommended latency also complies with the requested intervals")
{
    ConnParams p = kRequested;
    p.latency = kRecommendedLatency;
    CHECK(apple_violations(p) == 0);
    // 15 is the largest latency a 6 s timeout allows at 120 ms: 120 x 16 x 3 = 5.76 s < 6 s.
    p.latency = 15;
    CHECK(apple_violations(p) == 0);
    p.latency = 16;  // 120 x 17 x 3 = 6.12 s
    CHECK(apple_violations(p) == kRuleTimeoutAbove3Events);
}

TEST_CASE("conn_params: the old 90-105 ms request broke the Watch rule C12")
{
    const ConnParams old{72, 84, 0, 600};
    CHECK(general_violations(old) == 0);  // fine for an iPhone
    CHECK((watch_violations(old) & kRuleWatchMaxAtLeastMinPlus30ms) != 0);
    CHECK((watch_violations(old) & kRuleWatchMaxMultipleOf30ms) != 0);  // 105 ms
    CHECK((watch_violations(old) & kRuleWatchMinMultipleOf30ms) == 0);  // 90 ms is fine
}

TEST_CASE("conn_params: C3 latency at most 30")
{
    // 15 ms intervals so that C9/C10 do not trigger first: 15 x 31 = 465 ms.
    const ConnParams ok{iv(15), iv(30), 30, to(6000)};
    CHECK((general_violations(ok) & kRuleLatencyAtMost30) == 0);
    const ConnParams bad{iv(15), iv(30), 31, to(6000)};
    CHECK((general_violations(bad) & kRuleLatencyAtMost30) != 0);
}

TEST_CASE("conn_params: C4 supervision timeout 6 s to 18 s, both ends included")
{
    ConnParams p = kRequested;
    p.timeout = to(6000);
    CHECK((general_violations(p) & kRuleTimeout6To18s) == 0);
    p.timeout = to(18000);
    CHECK((general_violations(p) & kRuleTimeout6To18s) == 0);
    p.timeout = to(5990);
    CHECK((general_violations(p) & kRuleTimeout6To18s) != 0);
    p.timeout = to(18010);
    CHECK((general_violations(p) & kRuleTimeout6To18s) != 0);
}

TEST_CASE("conn_params: C5/C6/C7 minimum interval 15 ms .. 2 s and a multiple of 15 ms")
{
    CHECK((general_violations({iv(15), iv(30), 0, to(6000)}) & kRuleMinAtLeast15ms) == 0);
    // 7.5 ms (6 units) is below 15 ms and also not a multiple of it.
    CHECK((general_violations({6, iv(30), 0, to(6000)}) & kRuleMinAtLeast15ms) != 0);
    CHECK((general_violations({6, iv(30), 0, to(6000)}) & kRuleMinMultipleOf15ms) != 0);
    CHECK((general_violations({iv(1995), iv(2010), 0, to(18000)}) & kRuleMinAtMost2s) == 0);
    CHECK((general_violations({iv(2010), iv(2025), 0, to(18000)}) & kRuleMinAtMost2s) != 0);
    CHECK((general_violations({iv(100), iv(120), 0, to(6000)}) & kRuleMinMultipleOf15ms) != 0);
    CHECK((general_violations({iv(105), iv(120), 0, to(6000)}) & kRuleMinMultipleOf15ms) == 0);
}

TEST_CASE("conn_params: C8 max at least min + 15 ms, or both exactly 15 ms")
{
    CHECK((general_violations({iv(90), iv(105), 0, to(6000)}) & kRuleMaxAtLeastMinPlus15ms) == 0);
    CHECK((general_violations({iv(90), iv(100), 0, to(6000)}) & kRuleMaxAtLeastMinPlus15ms) != 0);
    CHECK((general_violations({iv(90), iv(90), 0, to(6000)}) & kRuleMaxAtLeastMinPlus15ms) != 0);
    CHECK((general_violations({iv(15), iv(15), 0, to(6000)}) & kRuleMaxAtLeastMinPlus15ms) == 0);
    // max below min is never valid.
    CHECK((general_violations({iv(120), iv(90), 0, to(6000)}) & kRuleMaxNotBelowMin) != 0);
    CHECK((general_violations({iv(90), iv(120), 0, to(6000)}) & kRuleMaxNotBelowMin) == 0);
}

TEST_CASE("conn_params: C9 max x (latency + 1) at most 6 s and C10 timeout above three times that")
{
    // 120 ms x 50 = 6.0 s exactly: allowed by C9; C10 needs a timeout above 18 s, not possible.
    const ConnParams edge{iv(90), iv(120), 49, to(18000)};
    CHECK((general_violations(edge) & kRuleMaxTimesLatencyAtMost6s) == 0);
    CHECK((general_violations(edge) & kRuleTimeoutAbove3Events) != 0);
    const ConnParams over{iv(90), iv(120), 50, to(18000)};
    CHECK((general_violations(over) & kRuleMaxTimesLatencyAtMost6s) != 0);
    // C10 is strict: timeout == 3 x span fails, one unit more passes.
    const ConnParams eq{iv(90), iv(120), 4, to(1800 + 4200)};  // span 600 ms, 3 x = 1.8 s
    CHECK((general_violations(eq) & kRuleTimeoutAbove3Events) == 0);
    const ConnParams strict{iv(1500), iv(2000), 0, to(6000)};  // 3 x 2 s = 6 s, not above
    CHECK((general_violations(strict) & kRuleTimeoutAbove3Events) != 0);
    const ConnParams strict_ok{iv(1500), iv(2000), 0, to(6010)};
    CHECK((general_violations(strict_ok) & kRuleTimeoutAbove3Events) == 0);
}

TEST_CASE("conn_params: C11 Watch minimum at least 30 ms and a multiple of 30 ms")
{
    CHECK((watch_violations({iv(30), iv(60), 0, to(6000)}) & kRuleWatchMinMultipleOf30ms) == 0);
    CHECK((watch_violations({iv(15), iv(60), 0, to(6000)}) & kRuleWatchMinMultipleOf30ms) != 0);
    CHECK((watch_violations({iv(45), iv(90), 0, to(6000)}) & kRuleWatchMinMultipleOf30ms) != 0);
    CHECK((watch_violations({iv(0), iv(30), 0, to(6000)}) & kRuleWatchMinMultipleOf30ms) != 0);
}

TEST_CASE("conn_params: C12 Watch max at least min + 30 ms, or both exactly 30 ms")
{
    CHECK((watch_violations({iv(90), iv(120), 0, to(6000)}) & kRuleWatchMaxAtLeastMinPlus30ms) == 0);
    CHECK((watch_violations({iv(90), iv(105), 0, to(6000)}) & kRuleWatchMaxAtLeastMinPlus30ms) != 0);
    CHECK((watch_violations({iv(30), iv(30), 0, to(6000)}) & kRuleWatchMaxAtLeastMinPlus30ms) == 0);
    CHECK((watch_violations({iv(60), iv(60), 0, to(6000)}) & kRuleWatchMaxAtLeastMinPlus30ms) != 0);
}

TEST_CASE("conn_params: project rules P1/P2 hold the maximum to the 15 / 30 ms grid")
{
    CHECK((general_violations({iv(90), iv(110), 0, to(6000)}) & kRuleMaxMultipleOf15ms) != 0);
    CHECK((general_violations({iv(90), iv(105), 0, to(6000)}) & kRuleMaxMultipleOf15ms) == 0);
    CHECK((watch_violations({iv(90), iv(135), 0, to(6000)}) & kRuleWatchMaxMultipleOf30ms) != 0);
    CHECK((watch_violations({iv(90), iv(150), 0, to(6000)}) & kRuleWatchMaxMultipleOf30ms) == 0);
}

TEST_CASE("conn_params: every rule bit is distinct")
{
    const std::uint32_t all[] = {kRuleLatencyAtMost30, kRuleTimeout6To18s, kRuleMinAtLeast15ms,
                     kRuleMinAtMost2s, kRuleMinMultipleOf15ms, kRuleMaxAtLeastMinPlus15ms,
                     kRuleMaxTimesLatencyAtMost6s, kRuleTimeoutAbove3Events,
                     kRuleWatchMinMultipleOf30ms, kRuleWatchMaxAtLeastMinPlus30ms,
                     kRuleMaxMultipleOf15ms, kRuleWatchMaxMultipleOf30ms, kRuleMaxNotBelowMin};
    std::uint32_t seen = 0;
    for (const std::uint32_t r : all) {
        CHECK((seen & r) == 0);
        seen |= r;
    }
}

TEST_CASE("conn_params: radio event model, latency 0 versus the recommended latency")
{
    // 1 data event per second (CSC + CPS go out together).
    CHECK(events_per_s_x1000(iv(120), 0, 1) == 8333);
    CHECK(events_per_s_x1000(iv(90), 0, 1) == 11111);
    CHECK(events_per_s_x1000(iv(120), 4, 1) == 1000 + 7333 / 5);   // 2466
    CHECK(events_per_s_x1000(iv(90), 4, 1) == 1000 + 10111 / 5);   // 3022
    CHECK(events_per_s_x1000(iv(120), 8, 1) == 1000 + 7333 / 9);   // 1814
    CHECK(events_per_s_x1000(iv(90), 8, 1) == 1000 + 10111 / 9);   // 2123
    // No data: only the latency bound; more data events than connection events: every event.
    CHECK(events_per_s_x1000(iv(120), 4, 0) == 8333 / 5);
    CHECK(events_per_s_x1000(iv(120), 4, 20) == 8333);
    CHECK(events_per_s_x1000(iv(120), 4, 9) == 8333);
}
