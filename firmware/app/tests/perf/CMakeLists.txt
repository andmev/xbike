# L2 test of the bench perf counters (src/perf_stats.cpp, docs/perf-ledger.md) on native_sim: the
# bench fake reed, the real event queue, app thread, AppCore and DisplayEngine (with a fake panel
# that takes bus time), CONFIG_XBIKE_PERF_STATS=y. Checks that the counters are sane.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_perf_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/adapters/reed_fake.cpp
  ${XBIKE_APP}/src/adapters/display/display_engine.cpp
  ${XBIKE_APP}/src/adapters/display/panel_control.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
  ${XBIKE_APP}/src/perf_stats.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
