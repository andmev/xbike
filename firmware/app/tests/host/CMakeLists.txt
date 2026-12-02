# Host unit tests for the Zephyr-free parts of the app adapters (pure headers and classes under
# src/adapters/**). Run with firmware/scripts/test_app_host.sh. Same flags as the core host tests:
# clang, ASan + UBSan, -Werror -Wconversion.
cmake_minimum_required(VERSION 3.20)
project(xbike_app_host_tests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

set(APP_SRC ${CMAKE_CURRENT_LIST_DIR}/../../src)
set(CORE_SRC ${CMAKE_CURRENT_LIST_DIR}/../../../core/src)
file(GLOB XBIKE_CORE_SOURCES CONFIGURE_DEPENDS ${CORE_SRC}/*.cpp)
set(HOST_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -O0 -g)

add_executable(xbike_app_host_tests
  main.cpp
  test_ble_address.cpp
  test_ble_logic.cpp
  test_conn_params.cpp
  test_adv_data.cpp
  test_serial_number.cpp
  test_battery_status.cpp
  test_diagnostics.cpp
  test_usb_touch_logic.cpp
  test_pulse_probe_math.cpp
  test_pulse_probe_replay.cpp
  test_watchdog_logic.cpp
  test_frame_convert.cpp
  test_reed_pullup_policy.cpp
  test_reed_edge_settle.cpp
  test_button_edge_settle.cpp
  test_perf_replay.cpp
  test_pulse_probe_edges.cpp
  test_adapter_edges.cpp
  test_panel_control.cpp
  test_frame_regions.cpp
  test_event_pack.cpp
  test_battery_test_ramp.cpp
  perf/replay.cpp
  perf/sessions.cpp
  ${APP_SRC}/adapters/ble/ble_logic.cpp
  ${APP_SRC}/adapters/ble/diagnostics.cpp
  ${APP_SRC}/adapters/reed/pullup_policy.cpp
  ${APP_SRC}/adapters/display/panel_control.cpp
  # The whole core: the reed chain for the end-to-end policy tests, AppCore for the perf replay.
  ${XBIKE_CORE_SOURCES}
)
target_include_directories(xbike_app_host_tests PRIVATE
  ${APP_SRC}  # event_pack.h
  ${APP_SRC}/adapters/ble
  ${APP_SRC}/adapters
  ${APP_SRC}/adapters/watchdog
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/include
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/gen
  ${CMAKE_CURRENT_LIST_DIR}/perf
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/test)  # third_party/doctest.h
target_compile_options(xbike_app_host_tests PRIVATE -Wall -Wextra -Werror -Wconversion ${HOST_FLAGS})
target_link_options(xbike_app_host_tests PRIVATE ${HOST_FLAGS})
# test_perf_replay.cpp checks that the harness replays the product's display configuration.
target_compile_definitions(xbike_app_host_tests PRIVATE
  XBIKE_KCONFIG_XBIKE="${CMAKE_CURRENT_LIST_DIR}/../../Kconfig.xbike"
  XBIKE_BOARD_OVERLAY="${CMAKE_CURRENT_LIST_DIR}/../../boards/xiao_ble.overlay")
add_test(NAME app_host COMMAND xbike_app_host_tests)

# The files under test must stay Zephyr-free. grep exits 1 only when every file was read and none
# matched: a missing file (exit 2) fails the test as well.
add_test(NAME no_zephyr_includes COMMAND sh -c
  "grep -nE '<zephyr/' ${APP_SRC}/adapters/ble/ble_address.h ${APP_SRC}/adapters/ble/ble_logic.h ${APP_SRC}/adapters/ble/ble_logic.cpp ${APP_SRC}/adapters/ble/diagnostics.h ${APP_SRC}/adapters/ble/diagnostics.cpp ${APP_SRC}/adapters/pulse_probe_math.h ${APP_SRC}/adapters/pulse_probe_replay.h ${APP_SRC}/adapters/watchdog/reset_logic.h ${APP_SRC}/adapters/usb/touch_logic.h ${APP_SRC}/adapters/reed/pullup_policy.h ${APP_SRC}/adapters/reed/pullup_policy.cpp ${APP_SRC}/adapters/edge_settle.h ${APP_SRC}/event_pack.h ${APP_SRC}/adapters/battery_test_ramp.h; test $? -eq 1")
# The Apple-guideline checks and the Device Information / Battery Level Status values (R7) likewise.
add_test(NAME ble_r7_no_zephyr_includes COMMAND sh -c
  "grep -nE '<zephyr/' ${APP_SRC}/adapters/ble/conn_params.h ${APP_SRC}/adapters/ble/adv_data.h ${APP_SRC}/adapters/ble/serial_number.h ${APP_SRC}/adapters/ble/battery_status.h; test $? -eq 1")
# The display adapter's pure parts (FW3.6) likewise.
add_test(NAME display_no_zephyr_includes COMMAND sh -c
  "grep -nE '<zephyr/' ${APP_SRC}/adapters/display/frame_convert.h ${APP_SRC}/adapters/display/display_device.h ${APP_SRC}/adapters/display/display_stats.h ${APP_SRC}/adapters/display/panel_control.h ${APP_SRC}/adapters/display/panel_control.cpp ${APP_SRC}/adapters/display/frame_regions.h; test $? -eq 1")

# The performance harness (firmware/scripts/perf_host.sh, docs/perf-ledger.md): the real core, the
# adapter's frame conversion and the replayed sessions, optimised and without sanitizers so that its
# wall times mean something. Not a test and never part of the product image.
add_executable(xbike_perf_host perf/perf_host_main.cpp perf/replay.cpp perf/sessions.cpp
  ${APP_SRC}/adapters/display/panel_control.cpp ${XBIKE_CORE_SOURCES})
target_include_directories(xbike_perf_host PRIVATE
  ${APP_SRC}/adapters
  ${CORE_SRC}
  ${CMAKE_CURRENT_LIST_DIR}/perf
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/include
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/gen)
target_compile_options(xbike_perf_host PRIVATE -O2 -Wall -Wextra -Werror)
# The harness must run to the end (a smoke test; the numbers themselves are read by perf_host.sh).
add_test(NAME perf_host_smoke COMMAND xbike_perf_host --repeats 1 --iterations 10)
