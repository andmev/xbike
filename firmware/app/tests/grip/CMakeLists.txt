# L2 test of the grip adapter (src/adapters/grip_gpio.cpp, FW3.14) on native_sim: D6 and D7 are gpio_emul pins, the
# ride comes from the bench fake reed, and the real event queue, app thread and AppCore run in between.
cmake_minimum_required(VERSION 3.20.0)
set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
# The "xbike,grip" binding lives in firmware/app/dts/bindings.
list(APPEND DTS_ROOT ${XBIKE_APP})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_grip_test LANGUAGES C CXX)

target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/adapters/grip_gpio.cpp
  ${XBIKE_APP}/src/adapters/reed_fake.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
