# L2 test of the app spine on native_sim: the real event queue, app thread and AppCore, with
# recording stub adapters (docs/firmware-architecture.md 8.1).
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_spine_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/app_thread.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
