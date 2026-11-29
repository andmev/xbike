#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "third_party/doctest.h"
#include "xbike/power_model.h"

using namespace xbike;

TEST_CASE("power_model: golden vectors within 0.5 W") {
  std::FILE* f = std::fopen(XBIKE_TEST_DATA_DIR "/power_vectors.csv", "r");
  REQUIRE(f != nullptr);
  char line[128];
  REQUIRE(std::fgets(line, sizeof line, f) != nullptr);  // header
  int rows = 0;
  float max_err = 0.0f;
  while (std::fgets(line, sizeof line, f) != nullptr) {
    unsigned level = 0;
    float rpm = 0.0f;
    float w = 0.0f;
    REQUIRE(std::sscanf(line, "%u,%f,%f", &level, &rpm, &w) == 3);
    const float got = power_watts_f(static_cast<std::uint8_t>(level), rpm);
    const float err = std::fabs(got - w);
    if (err > max_err) max_err = err;
    CHECK_MESSAGE(err <= 0.5f, "level " << level << " rpm " << rpm);
    ++rows;
  }
  std::fclose(f);
  CHECK(rows == 368);
  std::printf("power_model max golden error: %.6f W\n", static_cast<double>(max_err));
}

TEST_CASE("power_model: zero and invalid cadence give 0") {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  for (std::uint8_t l = 1; l <= 16; ++l) {
    CHECK(power_watts(l, 0.0f) == 0);
    CHECK(power_watts(l, -5.0f) == 0);
    CHECK(power_watts(l, nan) == 0);
    CHECK(power_watts(l, inf) == 0);
    CHECK(power_watts(l, -inf) == 0);
    CHECK(power_watts_f(l, nan) == 0.0f);
  }
}

TEST_CASE("power_model: cadence above 130 rpm is clamped") {
  for (std::uint8_t l = 1; l <= 16; ++l) {
    const std::uint16_t ref = power_watts(l, 130.0f);
    CHECK(ref > 0);
    CHECK(power_watts(l, 131.0f) == ref);
    CHECK(power_watts(l, 200.0f) == ref);
    CHECK(power_watts(l, 10000.0f) == ref);
    CHECK(power_watts(l, std::numeric_limits<float>::max()) == ref);
  }
}

TEST_CASE("power_model: level outside 1..16 gives 0") {
  CHECK(power_watts(0, 80.0f) == 0);
  CHECK(power_watts(17, 80.0f) == 0);
  CHECK(power_watts(255, 80.0f) == 0);
  CHECK(power_watts_f(0, 80.0f) == 0.0f);
}

TEST_CASE("power_model: monotonic in level and in cadence") {
  for (float rpm = 20.0f; rpm <= 130.0f; rpm += 5.0f) {
    for (std::uint8_t l = 1; l < 16; ++l) {
      CHECK(power_watts_f(static_cast<std::uint8_t>(l + 1), rpm) >= power_watts_f(l, rpm));
    }
  }
  for (std::uint8_t l = 1; l <= 16; ++l) {
    for (float rpm = 20.0f; rpm < 130.0f; rpm += 5.0f) {
      CHECK(power_watts_f(l, rpm + 5.0f) >= power_watts_f(l, rpm));
    }
  }
}

TEST_CASE("power_model: documented spot checks") {
  CHECK(std::fabs(power_watts_f(8, 80.0f) - 59.0f) <= 1.0f);
  CHECK(std::fabs(power_watts_f(16, 90.0f) - 330.0f) <= 1.0f);
}

TEST_CASE("power_model: rounding to nearest watt") {
  const float f = power_watts_f(8, 80.0f);
  CHECK(static_cast<float>(power_watts(8, 80.0f)) == std::floor(f + 0.5f));
}
