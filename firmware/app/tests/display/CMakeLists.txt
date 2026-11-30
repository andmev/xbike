# L2 test of the display adapter on native_sim (FW3.6): the real DisplayEngine (mailbox, display
# thread, power order, back-off) against a fake DisplayDevice; the real ZephyrPanel against Zephyr's
# dummy display; and a ride through the real app thread and AppCore with a display that fails
# every call.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_display_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  src/flaky_display.c
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
  ${XBIKE_APP}/src/adapters/display/display_engine.cpp
  ${XBIKE_APP}/src/adapters/display/panel_control.cpp
  ${XBIKE_APP}/src/adapters/display/zephyr_panel.cpp
  ${XBIKE_APP}/src/adapters/display_null.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
