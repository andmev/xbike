# L2 test of the real reed adapter (src/adapters/reed_gpio.cpp) on native_sim, the pin being a
# gpio_emul pin (docs/firmware-architecture.md 8.1; catalogue R2, R9, R10).
cmake_minimum_required(VERSION 3.20.0)
set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
# The "xbike,reed" binding lives in firmware/app/dts/bindings.
list(APPEND DTS_ROOT ${XBIKE_APP})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_reed_test LANGUAGES C CXX)

target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/adapters/reed_gpio.cpp
  ${XBIKE_APP}/src/adapters/reed/pullup_policy.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
