# L2 test of the store adapter (FW2.7) on native_sim: the real store_settings.cpp over Zephyr settings
# (NVS) on the flash simulator, laid out like the target (32 kB partition, 4 kB sectors, 4-byte
# write block), plus the diagnostics snapshot.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_store_test LANGUAGES C CXX)

set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE
  src/main.cpp
  src/test_store.cpp
  src/test_diag.cpp
  ${XBIKE_APP}/src/adapters/store_settings.cpp
  ${XBIKE_APP}/src/adapters/store/store_codec.cpp
  ${XBIKE_APP}/src/adapters/store/diag_snapshot.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)

add_subdirectory(${XBIKE_APP}/../core ${CMAKE_CURRENT_BINARY_DIR}/xbike_core)
target_link_libraries(xbike_core PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE xbike_core)
