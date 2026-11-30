// Every input that once broke a fuzz target (firmware/core/fuzz), replayed as a regular test. A crash
// artefact from firmware/scripts/fuzz.sh is committed under test/data/fuzz/<target>/ before it is fixed,
// so the fix is test-first and the input stays covered.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../fuzz/app_core_driver.h"
#include "third_party/doctest.h"

namespace {

std::vector<std::filesystem::path> inputs(const char* target) {
  std::vector<std::filesystem::path> out;
  const std::filesystem::path dir = std::filesystem::path(XBIKE_TEST_DATA_DIR) / "fuzz" / target;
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
  const auto files = inputs("app_core");
  REQUIRE(files.size() >= 2);
  for (const auto& p : files) {
    CAPTURE(p.filename().string());
    const std::vector<std::uint8_t> b = bytes(p);
    REQUIRE_FALSE(b.empty());
    CHECK(fuzz::run_app_core(b.data(), b.size()) == "");
  }
}
