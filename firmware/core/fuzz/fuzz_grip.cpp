// Grip touch fed arbitrary level reports, polls and time streams: see grip_driver.h for the decoding
// and the invariants. A failing input is kept by libFuzzer; commit it under test/data/fuzz/grip/ and it
// is replayed by test_fuzz_regressions.cpp.
#include <cstdio>
#include <cstdlib>

#include "grip_driver.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string bad = fuzz::run_grip(data, size);
  if (!bad.empty()) {
    std::fprintf(stderr, "INVARIANT VIOLATED: %s\n", bad.c_str());
    std::abort();
  }
  return 0;
}
