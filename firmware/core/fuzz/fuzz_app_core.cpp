// (v) The whole AppCore with an arbitrary event stream decoded from bytes: see app_core_driver.h for the
// decoding and the invariants (cadence never blocked, no silent command-queue overflow, no deadline in
// the past). A failing input is kept by libFuzzer; commit it under test/data/fuzz/app_core/ and it is
// replayed by test_fuzz_regressions.cpp.
#include <cstdio>

#include "app_core_driver.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string bad = fuzz::run_app_core(data, size);
  if (!bad.empty()) {
    std::fprintf(stderr, "INVARIANT VIOLATED: %s\n", bad.c_str());
    std::abort();
  }
  return 0;
}
