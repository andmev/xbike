#include <array>
#include <cstdint>
#include <vector>

#include "ref_receiver.h"
#include "third_party/doctest.h"
#include "xbike/cps_codec.h"
#include "xbike/csc_codec.h"

using namespace xbike;

TEST_CASE("cps: constants") {
  CHECK(kCpsFlagsCrankData == 0x0020);
  CHECK(kCpsFeatureCrankData == 0x00000008);
  CHECK(kCpsSensorLocation == 6);
  CHECK(kCpsMaxPowerW == 32767);
}

TEST_CASE("cps measurement: golden bytes") {
  // flags 0x0020 -> 20 00 ; power 250 = 0x00FA -> FA 00 ; revs 0x0102 -> 02 01 ; time 0x0304 -> 04 03.
  CHECK(encode_cps_measurement(250, 0x0102, 0x0304) ==
        std::array<std::uint8_t, 8>{0x20, 0x00, 0xFA, 0x00, 0x02, 0x01, 0x04, 0x03});
  // power 0x1234 = 4660 -> 34 12.
  CHECK(encode_cps_measurement(0x1234, 0, 0) ==
        std::array<std::uint8_t, 8>{0x20, 0x00, 0x34, 0x12, 0x00, 0x00, 0x00, 0x00});
  // power 32767 = 0x7FFF -> FF 7F ; revs/time FFFF.
  CHECK(encode_cps_measurement(32767, 0xFFFF, 0xFFFF) ==
        std::array<std::uint8_t, 8>{0x20, 0x00, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("cps feature: bit 3, u32 little-endian") {
  CHECK(encode_cps_feature() == std::array<std::uint8_t, 4>{0x08, 0x00, 0x00, 0x00});
}

TEST_CASE("cps: power clamp") {
  CHECK(clamp_power_w(-5) == 0);
  CHECK(clamp_power_w(0) == 0);
  CHECK(clamp_power_w(1) == 1);
  CHECK(clamp_power_w(32767) == 32767);
  CHECK(clamp_power_w(32768) == 32767);
  CHECK(clamp_power_w(40000) == 32767);
  CHECK(clamp_power_w(INT32_MIN) == 0);
  CHECK(clamp_power_w(INT32_MAX) == 32767);
  // In packets: bytes 2..3.
  CHECK(encode_cps_measurement(-5, 0, 0)[2] == 0x00);
  CHECK(encode_cps_measurement(-5, 0, 0)[3] == 0x00);
  CHECK(encode_cps_measurement(0, 0, 0)[2] == 0x00);
  const auto top = encode_cps_measurement(40000, 0, 0);  // would wrap to 0x9C40 without clamp
  CHECK(top[2] == 0xFF);
  CHECK(top[3] == 0x7F);
  const auto exact = encode_cps_measurement(32767, 0, 0);
  CHECK(exact[2] == 0xFF);
  CHECK(exact[3] == 0x7F);
}

TEST_CASE("cps: 60 revolutions 1000 ms apart give 60 rpm") {
  ref::Crank prev = ref::decode_cps(encode_cps_measurement(100, 0, 0));
  for (std::uint32_t k = 1; k <= 60; ++k) {
    const auto cur = ref::decode_cps(encode_cps_measurement(100, static_cast<std::uint16_t>(k),
                                                            static_cast<std::uint16_t>(1024 * k)));
    CHECK(ref::cadence_rpm(ref::delta(cur, prev)) == doctest::Approx(60.0));
    prev = cur;
  }
}

TEST_CASE("cps and csc carry identical crank fields for the same counters") {
  const std::uint16_t values[] = {0, 1, 255, 256, 0x0102, 32767, 32768, 65534, 65535};
  for (const auto revs : values) {
    for (const auto time : values) {
      const auto csc = encode_csc_measurement(revs, time);
      const auto cps = encode_cps_measurement(123, revs, time);
      CHECK(csc[1] == cps[4]);
      CHECK(csc[2] == cps[5]);
      CHECK(csc[3] == cps[6]);
      CHECK(csc[4] == cps[7]);
      const auto a = ref::decode_csc(csc);
      const auto b = ref::decode_cps(cps);
      CHECK(a.revs == revs);
      CHECK(a.revs == b.revs);
      CHECK(a.time == time);
      CHECK(a.time == b.time);
    }
  }
}

namespace {

// Simulated crank: events at exact millisecond times; the packet snapshot is what a sensor
// holds at the packet instant (cumulative count, floor(ms*1024/1000) of the last event).
std::vector<std::uint64_t> make_events(const std::vector<std::uint32_t>& intervals_ms, std::uint64_t start_ms,
                                       std::uint64_t end_ms) {
  std::vector<std::uint64_t> ev;
  std::uint64_t t = start_ms;
  std::size_t i = 0;
  while (t <= end_ms) {
    ev.push_back(t);
    t += intervals_ms[i % intervals_ms.size()];
    ++i;
  }
  return ev;
}

// One packet per second; asserts no glitches against the true event times.
void run_phasing(const std::vector<std::uint32_t>& intervals_ms, std::uint16_t start_revs,
                 std::uint64_t start_ms, std::uint64_t duration_ms) {
  const std::uint64_t end_ms = start_ms + duration_ms;
  const auto events = make_events(intervals_ms, start_ms, end_ms);

  bool have_prev = false;
  ref::Crank prev_pkt{};
  std::uint64_t prev_event_ms = 0;
  std::size_t prev_event_idx = 0;
  int cadence_checks = 0;
  int packet_no = 0;

  for (std::uint64_t now = start_ms + 1000; now <= end_ms; now += 1000) {
    std::size_t idx = 0;  // last event at or before `now`
    while (idx + 1 < events.size() && events[idx + 1] <= now) {
      ++idx;
    }
    const auto revs = static_cast<std::uint16_t>(start_revs + idx + 1);  // events[0] is rev 1
    const auto time = static_cast<std::uint16_t>((events[idx] * 1024) / 1000);
    const auto csc = ref::decode_csc(encode_csc_measurement(revs, time));
    const auto cps = ref::decode_cps(encode_cps_measurement(150, revs, time));
    REQUIRE(csc.revs == cps.revs);
    REQUIRE(csc.time == cps.time);
    ++packet_no;

    bool event_changed = true;
    if (have_prev) {
      const auto d = ref::delta(csc, prev_pkt);
      // No negative delta: a backwards step would show up as a huge unsigned value.
      CHECK(d.revs <= 8);
      CHECK(d.time <= 4096);  // <= 4 s
      if (d.time != 0) {
        const double got = ref::cadence_rpm(d);
        const double span_ms = static_cast<double>(events[idx] - prev_event_ms);
        const double truth = static_cast<double>(idx - prev_event_idx) * 60000.0 / span_ms;
        if (packet_no > 2) {
          CHECK(got == doctest::Approx(truth).epsilon(0.05));
          ++cadence_checks;
        }
      } else {
        CHECK(d.revs == 0);  // same event time must mean same count
        event_changed = false;
      }
    }
    if (event_changed) {
      prev_event_ms = events[idx];
      prev_event_idx = idx;
    }
    prev_pkt = csc;
    have_prev = true;
  }
  CHECK(cadence_checks > 20);
}

}  // namespace

TEST_CASE("phasing: 150 s at several cadences, across wraps of revs and time") {
  // Start near 63.5 s so the event time (64 s) wraps early; revs start at 65500 so they wrap too.
  const std::uint64_t start = 63500;
  const std::uint16_t revs0 = 65500;
  SUBCASE("30 rpm") { run_phasing({2000}, revs0, start, 150000); }
  SUBCASE("60 rpm") { run_phasing({1000}, revs0, start, 150000); }
  SUBCASE("90 rpm") { run_phasing({667}, revs0, start, 150000); }
  SUBCASE("120 rpm") { run_phasing({500}, revs0, start, 150000); }
  SUBCASE("irregular") { run_phasing({800, 1200, 900, 1100, 700, 1300, 1000, 950, 1050}, revs0, start, 150000); }
  SUBCASE("60 s from zero, no wrap") { run_phasing({1000}, 0, 0, 60000); }
}
