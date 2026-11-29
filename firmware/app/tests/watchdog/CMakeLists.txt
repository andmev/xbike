# L2 test of the watchdog adapter's logic on native_sim (FW2.8): the real watchdog_core.cpp against
# a fake chip (native_sim has no nRF watchdog peripheral): the fake models the 60 s expiry. The
# nRF wiring (watchdog_nrf.cpp) is covered by the xiao_ble build and the bench checks.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_watchdog_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/adapters/watchdog/watchdog_core.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)
target_include_directories(app PRIVATE ${XBIKE_APP}/../core/include)
