// Every input that once broke a fuzz target (firmware/core/fuzz), replayed as a regular test. A crash
// artefact from firmware/scripts/fuzz.sh is committed under test/data/fuzz/<target>/ before it is fixed,
// so the fix is test-first and the input stays covered. Each directory is replayed with the
// decoding its inputs were found with.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../fuzz/app_core_driver.h"
#include "../fuzz/grip_driver.h"
#include "third_party/doctest.h"

namespace {

std::vector<std::filesystem::path> inputs(const char* target) {
  std::vector<std::filesystem::path> out;
  const std::filesystem::path dir = std::filesystem::path(XBIKE_TEST_DATA_DIR) / "fuzz" / target;
  if (!std::filesystem::is_directory(dir)) return out;
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    if (e.is_regular_file()) out.push_back(e.path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::uint8_t> bytes(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("fuzz regressions: fuzz_app_core inputs that once failed keep every invariant") {
  // app_core_v1/: found with the decoding before the time caps, replayed with that decoding.
  const auto v1 = inputs("app_core_v1");
  REQUIRE(v1.size() >= 2);
  for (const auto& p : v1) {
    CAPTURE(p.filename().string());
    const std::vector<std::uint8_t> b = bytes(p);
    REQUIRE_FALSE(b.empty());
    CHECK(fuzz::run_app_core_v1(b.data(), b.size()) == "");
  }
  // app_core/: inputs of the current decoding (none has failed yet).
  for (const auto& p : inputs("app_core")) {
    CAPTURE(p.filename().string());
    const std::vector<std::uint8_t> b = bytes(p);
    CHECK(fuzz::run_app_core(b.data(), b.size()) == "");
  }
}

TEST_CASE("fuzz regressions: fuzz_grip inputs that once failed keep every invariant") {
  // crash-ecc8b106 (CI, FW3.13): the stream starts at tick 394 577, the clock goes back, and two holds
  // celebrate a cooldown apart on the grip's clock; the target measured the gap from 394 577, a tick the
  // grip never saw.
  const auto in = inputs("grip");
  REQUIRE(in.size() >= 1);
  for (const auto& p : in) {
    CAPTURE(p.filename().string());
    const std::vector<std::uint8_t> b = bytes(p);
    REQUIRE_FALSE(b.empty());
    CHECK(fuzz::run_grip(b.data(), b.size()) == "");
  }
}
