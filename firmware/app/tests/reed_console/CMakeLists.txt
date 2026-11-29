# The reed suite (tests/reed) once more with CONFIG_XBIKE_REED_PULLUP=n (prj.conf here): wiring
# variant A, a bike that still has its console holding the line, keeps working (FW3.15).
cmake_minimum_required(VERSION 3.20.0)
set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
set(XBIKE_REED_TEST ${CMAKE_CURRENT_LIST_DIR}/../reed)
set(DTC_OVERLAY_FILE ${XBIKE_REED_TEST}/boards/native_sim_native_64.overlay)
list(APPEND DTS_ROOT ${XBIKE_APP})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_reed_console_test LANGUAGES C CXX)

target_sources(app PRIVATE
  ${XBIKE_REED_TEST}/src/main.cpp
  ${XBIKE_APP}/src/adapters/reed_gpio.cpp
  ${XBIKE_APP}/src/adapters/reed/pullup_policy.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
