# L2 test of the bench fake reed (src/adapters/reed_fake.cpp) on native_sim with the real AppCore
# and a stub BLE adapter (docs/firmware-architecture.md 8.1).
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_bench_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/adapters/reed_fake.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
