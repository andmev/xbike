cmake_minimum_required(VERSION 3.20)
project(xbike_core LANGUAGES CXX)

option(XBIKE_CORE_HOST_TESTS "Build host unit tests (sanitizers, coverage)" OFF)

# The library itself: hardware-free, no host-only flags, usable from a Zephyr app.
file(GLOB XBIKE_CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
add_library(xbike_core STATIC ${XBIKE_CORE_SOURCES})
# gen/ holds generated headers (power_table.h), included as <power_table.h>.
target_include_directories(xbike_core PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include ${CMAKE_CURRENT_LIST_DIR}/gen)
target_compile_features(xbike_core PUBLIC cxx_std_17)
target_compile_options(xbike_core PRIVATE -Wall -Wextra -Werror -Wconversion)

# Stricter warnings for the host builds (tests, fuzzers, static analysis). Not added to the Zephyr build
# yet: GCC for the target has not been run with them (R3), so they could break the firmware build.
set(XBIKE_STRICT_WARNINGS -Wshadow -Wdouble-promotion -Wformat=2 -Wundef -Wcast-align -Wnull-dereference
    -Wimplicit-fallthrough)
if(XBIKE_CORE_HOST_TESTS OR XBIKE_CORE_FUZZ)
  target_compile_options(xbike_core PRIVATE ${XBIKE_STRICT_WARNINGS})
endif()

if(XBIKE_CORE_HOST_TESTS)
  enable_testing()
  # The profile path is built into the binary: running xbike_core_tests by hand (without ctest's
  # LLVM_PROFILE_FILE) then writes into the build directory, never a default.profraw in the
  # current directory (one was once committed from firmware/core/).
  set(XBIKE_HOST_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all
      -fprofile-instr-generate=${CMAKE_BINARY_DIR}/xbike-%p.profraw -fcoverage-mapping
      -fno-omit-frame-pointer -O0 -g)
  target_compile_options(xbike_core PRIVATE ${XBIKE_HOST_FLAGS})
  target_link_options(xbike_core PUBLIC ${XBIKE_HOST_FLAGS})

  file(GLOB XBIKE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/test/*.cpp)
  add_executable(xbike_core_tests ${XBIKE_TEST_SOURCES})
  target_link_libraries(xbike_core_tests PRIVATE xbike_core)
  # Tests read golden data from here: XBIKE_TEST_DATA_DIR "/power_vectors.csv", "/coast/index.csv", ...
  target_compile_definitions(xbike_core_tests PRIVATE XBIKE_TEST_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/test/data")
  target_compile_options(xbike_core_tests PRIVATE -Wall -Wextra -Werror -Wconversion ${XBIKE_HOST_FLAGS})
  add_test(NAME unit COMMAND xbike_core_tests)
  set_tests_properties(unit PROPERTIES ENVIRONMENT "LLVM_PROFILE_FILE=${CMAKE_BINARY_DIR}/xbike-%p.profraw")

  add_test(NAME no_zephyr_includes
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/test/check_no_zephyr.sh ${CMAKE_CURRENT_LIST_DIR})
endif()

# libFuzzer targets (firmware/core/fuzz, firmware/scripts/fuzz.sh): clang only. The library is built
# with the same sanitizers so the fuzzers see inside it; _GLIBCXX_ASSERTIONS bounds-checks std::array.
option(XBIKE_CORE_FUZZ "Build the libFuzzer targets (clang)" OFF)
if(XBIKE_CORE_FUZZ)
  set(XBIKE_FUZZ_FLAGS -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=all
      -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS -O1 -g)
  target_compile_options(xbike_core PRIVATE ${XBIKE_FUZZ_FLAGS})
  add_subdirectory(fuzz)
endif()
