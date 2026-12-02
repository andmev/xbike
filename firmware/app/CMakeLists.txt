cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_bridge LANGUAGES C CXX)

# The spine (event queue, app thread, start order).
target_sources(app PRIVATE
  src/main.cpp
  src/event_queue.cpp
  src/app_thread.cpp
)
target_include_directories(app PRIVATE src)

# Adapters: one line each, so the reed, BLE, battery, store and watchdog packages replace their
# own null stub without touching each other's lines.
# ble_cycling (FW2.3): the Zephyr adapter, its GATT tables (C) and the Zephyr-free logic.
target_sources(app PRIVATE
  src/adapters/ble_cycling_zephyr.cpp
  src/adapters/ble/gatt_tables.c
  src/adapters/ble/sdc_vs.c
  src/adapters/ble/ble_logic.cpp
  src/adapters/ble/diagnostics.cpp
)
# Firmware version for Device Information 0x2A26 and Diagnostics (docs/releasing.md: from the
# tag). -DXBIKE_FW_VERSION=<x> wins; otherwise `git describe`, else "0.0.0-dev" (e.g. a worktree
# whose .git points outside the container). Read at configure time.
if(NOT XBIKE_FW_VERSION AND DEFINED ENV{XBIKE_FW_VERSION} AND NOT "$ENV{XBIKE_FW_VERSION}" STREQUAL "")
  set(XBIKE_FW_VERSION "$ENV{XBIKE_FW_VERSION}")
endif()
if(NOT XBIKE_FW_VERSION)
  # safe.directory: in a container the checkout belongs to another user.
  execute_process(COMMAND git -c safe.directory=* describe --tags --always --dirty
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE XBIKE_FW_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE xbike_git_rc ERROR_QUIET)
  if(NOT xbike_git_rc EQUAL 0 OR NOT XBIKE_FW_VERSION)
    set(XBIKE_FW_VERSION "0.0.0-dev")
  endif()
endif()
string(REGEX REPLACE "^v" "" XBIKE_FW_VERSION "${XBIKE_FW_VERSION}")
message(STATUS "xbike firmware version: ${XBIKE_FW_VERSION}")
set_property(SOURCE src/adapters/ble_cycling_zephyr.cpp src/main.cpp APPEND PROPERTY
  COMPILE_DEFINITIONS "XBIKE_FW_VERSION=\"${XBIKE_FW_VERSION}\"")
target_sources(app PRIVATE src/adapters/led_gpio.cpp)
# display (FW3.6): the SSD1306 adapter (display_null.cpp stays for builds without a panel).
target_sources(app PRIVATE src/adapters/display_ssd1306.cpp src/adapters/display/display_engine.cpp
  src/adapters/display/zephyr_panel.cpp src/adapters/display/panel_control.cpp)
# buttons (FW3.5): the GPIO adapter.
target_sources(app PRIVATE src/adapters/buttons_gpio.cpp)
# The UF2 bootloader restart: EnterBootloader (both buttons 10 s, every build) and the USB touch.
target_sources(app PRIVATE src/adapters/bootloader.cpp)
target_sources(app PRIVATE src/adapters/power_nrf.cpp src/adapters/power_hw_nrf.cpp
                           src/adapters/power_off_pins.cpp)
# reed (FW2.2): the GPIO adapter; the bench variant swaps in the scripted fake. A release image must
# never contain the fake. Kconfig alone only DROPS a CONFIG_XBIKE_BENCH_FAKE_REED=y that lacks its
# dependency CONFIG_XBIKE_DEBUG_BUILD (a warning, the build goes on without the fake), so this check
# turns an attempt into an error: it reads every Kconfig input Zephyr merged (conf files, -D
# CONFIG_... options).
if(NOT CONFIG_XBIKE_DEBUG_BUILD)
  foreach(xbike_conf ${merge_config_files})
    file(STRINGS ${xbike_conf} xbike_fake_hit REGEX "^CONFIG_XBIKE_BENCH_FAKE_REED=y")
    if(xbike_fake_hit)
      message(FATAL_ERROR "CONFIG_XBIKE_BENCH_FAKE_REED=y in ${xbike_conf}, but this is not a debug-class "
                          "build (CONFIG_XBIKE_DEBUG_BUILD=n): the fake reed is for the bench variant "
                          "only, never for a release image")
    endif()
  endforeach()
endif()
# usb (bench): the 1200 baud touch into the UF2 bootloader. Same rule as the fake reed: a release image
# (no debug-class build, no USB stack) must never contain it, so an attempt is an error, not a silent drop.
if(NOT CONFIG_XBIKE_DEBUG_BUILD)
  foreach(xbike_conf ${merge_config_files})
    file(STRINGS ${xbike_conf} xbike_touch_hit REGEX "^CONFIG_XBIKE_USB_BOOTLOADER_TOUCH=y")
    if(xbike_touch_hit)
      message(FATAL_ERROR "CONFIG_XBIKE_USB_BOOTLOADER_TOUCH=y in ${xbike_conf}, but this is not a "
                          "debug-class build (CONFIG_XBIKE_DEBUG_BUILD=n): the bootloader touch is for "
                          "debug and bench images only, never for a release image")
    endif()
  endforeach()
endif()
if(CONFIG_XBIKE_USB_BOOTLOADER_TOUCH)
  target_sources(app PRIVATE src/adapters/usb_bootloader_touch.cpp)
endif()
# perf stats (bench, docs/perf-ledger.md): counters and timings on the debug console. Same rule: a
# release image must never contain them, so an attempt is an error, not a silent drop.
if(NOT CONFIG_XBIKE_DEBUG_BUILD)
  foreach(xbike_conf ${merge_config_files})
    file(STRINGS ${xbike_conf} xbike_perf_hit REGEX "^CONFIG_XBIKE_PERF_STATS=y")
    if(xbike_perf_hit)
      message(FATAL_ERROR "CONFIG_XBIKE_PERF_STATS=y in ${xbike_conf}, but this is not a debug-class "
                          "build (CONFIG_XBIKE_DEBUG_BUILD=n): the perf counters are for debug and "
                          "bench images only, never for a release image")
    endif()
  endforeach()
endif()
# battery test ramp (batdemo): a fake battery drop. Same rule: never in a release image.
if(NOT CONFIG_XBIKE_DEBUG_BUILD)
  foreach(xbike_conf ${merge_config_files})
    file(STRINGS ${xbike_conf} xbike_ramp_hit REGEX "^CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN=[1-9]")
    if(xbike_ramp_hit)
      message(FATAL_ERROR "CONFIG_XBIKE_BATTERY_TEST_RAMP_MV_PER_MIN>0 in ${xbike_conf}, but this is not "
                          "a debug-class build (CONFIG_XBIKE_DEBUG_BUILD=n): the fake battery drop is "
                          "for the batdemo variant only, never for a release image")
    endif()
  endforeach()
endif()
if(CONFIG_XBIKE_PERF_STATS)
  target_sources(app PRIVATE src/perf_stats.cpp)
endif()
if(CONFIG_XBIKE_BENCH_FAKE_REED)
  target_sources(app PRIVATE src/adapters/reed_fake.cpp)
else()
  target_sources(app PRIVATE src/adapters/reed_gpio.cpp src/adapters/reed/pullup_policy.cpp)
endif()
# pulse probe (bench): grip heart-rate board diagnostics. Same rule as the fake reed: a release image
# must never contain it, so an attempt is an error, not a silent drop.
if(NOT CONFIG_XBIKE_DEBUG_BUILD)
  foreach(xbike_conf ${merge_config_files})
    file(STRINGS ${xbike_conf} xbike_probe_hit REGEX "^CONFIG_XBIKE_PULSE_PROBE=y")
    if(xbike_probe_hit)
      message(FATAL_ERROR "CONFIG_XBIKE_PULSE_PROBE=y in ${xbike_conf}, but this is not a debug-class "
                          "build (CONFIG_XBIKE_DEBUG_BUILD=n): the pulse probe is for the bench "
                          "variant only, never for a release image")
    endif()
  endforeach()
endif()
if(CONFIG_XBIKE_PULSE_PROBE)
  target_sources(app PRIVATE src/adapters/pulse_probe.cpp)
endif()
# grip (FW3.14): the grips as a touch sensor on D6/D7, or the null adapter (the probe build, which uses the pins).
if(CONFIG_XBIKE_GRIP)
  target_sources(app PRIVATE src/adapters/grip_gpio.cpp)
else()
  target_sources(app PRIVATE src/adapters/grip_null.cpp)
endif()
# store (FW2.7): settings on NVS (store_null.cpp remains as the stub for builds without flash).
target_sources(app PRIVATE src/adapters/store_settings.cpp src/adapters/store/store_codec.cpp
  src/adapters/store/diag_snapshot.cpp)
# --- watchdog adapter begin --- (FW2.8)
target_sources(app PRIVATE src/adapters/watchdog_nrf.cpp src/adapters/watchdog/watchdog_core.cpp)
# --- watchdog adapter end ---
if(CONFIG_XBIKE_MATTER)
  target_sources(app PRIVATE src/adapters/home_null.cpp)
endif()

# Hardware-free logic, the same sources the host tests build.
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
# Our sources get the stricter warnings that Zephyr's headers allow (core/warnings.cmake).
include(${CMAKE_CURRENT_LIST_DIR}/../core/warnings.cmake)
target_compile_options(app PRIVATE ${XBIKE_APP_WARNINGS})
