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
set_property(SOURCE src/adapters/ble_cycling_zephyr.cpp APPEND PROPERTY
  COMPILE_DEFINITIONS "XBIKE_FW_VERSION=\"${XBIKE_FW_VERSION}\"")
target_sources(app PRIVATE src/adapters/led_gpio.cpp)
target_sources(app PRIVATE src/adapters/power_nrf.cpp src/adapters/power_hw_nrf.cpp)
target_sources(app PRIVATE src/adapters/reed_gpio.cpp)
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
