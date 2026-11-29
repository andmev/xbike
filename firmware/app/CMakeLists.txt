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
target_sources(app PRIVATE src/adapters/ble_cycling_null.cpp)
target_sources(app PRIVATE src/adapters/led_null.cpp)
target_sources(app PRIVATE src/adapters/power_null.cpp)
target_sources(app PRIVATE src/adapters/reed_null.cpp)
target_sources(app PRIVATE src/adapters/store_null.cpp)
target_sources(app PRIVATE src/adapters/watchdog_null.cpp)
if(CONFIG_XBIKE_MATTER)
  target_sources(app PRIVATE src/adapters/home_null.cpp)
endif()

# Hardware-free logic, the same sources the host tests build.
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
