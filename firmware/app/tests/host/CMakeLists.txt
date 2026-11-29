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
  ${APP_SRC}/adapters/ble/ble_logic.cpp
  ${APP_SRC}/adapters/ble/diagnostics.cpp
  ${APP_SRC}/adapters/reed/pullup_policy.cpp
  # The core's reed chain, for the end-to-end policy tests.
  ${CORE_SRC}/debounce.cpp
  ${CORE_SRC}/crank.cpp
  ${CORE_SRC}/cadence.cpp
  ${CORE_SRC}/ticks.cpp
)
target_include_directories(xbike_app_host_tests PRIVATE
  ${APP_SRC}/adapters/ble
  ${APP_SRC}/adapters
  ${APP_SRC}/adapters/watchdog
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/include
  ${CMAKE_CURRENT_LIST_DIR}/../../../core/test)  # third_party/doctest.h
target_compile_options(xbike_app_host_tests PRIVATE -Wall -Wextra -Werror -Wconversion ${HOST_FLAGS})
target_link_options(xbike_app_host_tests PRIVATE ${HOST_FLAGS})
add_test(NAME app_host COMMAND xbike_app_host_tests)

# The files under test must stay Zephyr-free.
add_test(NAME no_zephyr_includes COMMAND sh -c
  "! grep -nE '<zephyr/' ${APP_SRC}/adapters/ble/ble_address.h ${APP_SRC}/adapters/ble/ble_logic.h ${APP_SRC}/adapters/ble/ble_logic.cpp ${APP_SRC}/adapters/ble/diagnostics.h ${APP_SRC}/adapters/ble/diagnostics.cpp ${APP_SRC}/adapters/pulse_probe_math.h ${APP_SRC}/adapters/pulse_probe_replay.h${APP_SRC}/adapters/watchdog/reset_logic.h ${APP_SRC}/adapters/usb/touch_logic.h ${APP_SRC}/adapters/reed/pullup_policy.h ${APP_SRC}/adapters/reed/pullup_policy.cpp")
# The Apple-guideline checks and the Device Information / Battery Level Status values (R7) likewise.
add_test(NAME ble_r7_no_zephyr_includes COMMAND sh -c
  "! grep -nE '<zephyr/' ${APP_SRC}/adapters/ble/conn_params.h ${APP_SRC}/adapters/ble/adv_data.h ${APP_SRC}/adapters/ble/serial_number.h ${APP_SRC}/adapters/ble/battery_status.h")
# The display adapter's pure parts (FW3.6) likewise.
add_test(NAME display_no_zephyr_includes COMMAND sh -c
  "! grep -nE '<zephyr/' ${APP_SRC}/adapters/display/frame_convert.h ${APP_SRC}/adapters/display/display_device.h ${APP_SRC}/adapters/display/display_stats.h")
