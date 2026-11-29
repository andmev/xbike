#include <array>
#include <cstdint>

#include "ref_receiver.h"
#include "third_party/doctest.h"
#include "xbike/csc_codec.h"

using namespace xbike;

TEST_CASE("csc: constants") {
  CHECK(kCscFlagsCrankOnly == 0x02);
  CHECK(kCscFeatureCrankOnly == 0x0002);
  CHECK(kCscSensorLocation == 6);
}

TEST_CASE("csc measurement: golden bytes") {
  // revs 0x0102 -> 02 01 ; time 0x0304 -> 04 03 ; flags 0x02 first.
  const std::array<std::uint8_t, 5> expect{0x02, 0x02, 0x01, 0x04, 0x03};
  CHECK(encode_csc_measurement(0x0102, 0x0304) == expect);
  // All zero except flags.
  CHECK(encode_csc_measurement(0, 0) == std::array<std::uint8_t, 5>{0x02, 0, 0, 0, 0});
  // Max values: FF FF each.
  CHECK(encode_csc_measurement(0xFFFF, 0xFFFF) == std::array<std::uint8_t, 5>{0x02, 0xFF, 0xFF, 0xFF, 0xFF});
  // 1024 = 0x0400 -> 00 04 (one second of event time).
  CHECK(encode_csc_measurement(1, 1024) == std::array<std::uint8_t, 5>{0x02, 0x01, 0x00, 0x00, 0x04});
}

TEST_CASE("csc feature: 0x0002 little-endian") {
  CHECK(encode_csc_feature() == std::array<std::uint8_t, 2>{0x02, 0x00});
}

TEST_CASE("csc: 60 revolutions 1000 ms apart give 60 rpm") {
  // 1000 ms = 1024 units exactly. Packet k carries revs=k, time=1024*k.
  ref::Crank prev = ref::decode_csc(encode_csc_measurement(0, 0));
  for (std::uint32_t k = 1; k <= 60; ++k) {
    const auto cur = ref::decode_csc(
        encode_csc_measurement(static_cast<std::uint16_t>(k), static_cast<std::uint16_t>(1024 * k)));
    const auto d = ref::delta(cur, prev);
    CHECK(ref::cadence_rpm(d) == doctest::Approx(60.0));
    prev = cur;
  }
  // Whole span: 60 revs over 61440 units = 60 rpm.
  const auto first = ref::decode_csc(encode_csc_measurement(0, 0));
  const auto last = ref::decode_csc(encode_csc_measurement(60, 61440));
  CHECK(ref::cadence_rpm(ref::delta(last, first)) == doctest::Approx(60.0));
}
