# libFuzzer targets over the core (and the store adapter's pure value codec). Built by
# firmware/scripts/fuzz.sh with -DXBIKE_CORE_FUZZ=ON; one executable per target.
set(XBIKE_FUZZ_TARGETS fuzz_reed fuzz_ui fuzz_coast fuzz_journal fuzz_app_core fuzz_grip)
set(XBIKE_STORE_CODEC ${CMAKE_CURRENT_LIST_DIR}/../../app/src/adapters/store)
foreach(t ${XBIKE_FUZZ_TARGETS})
  add_executable(${t} ${CMAKE_CURRENT_LIST_DIR}/${t}.cpp)
  target_link_libraries(${t} PRIVATE xbike_core)
  target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/../test)
  target_compile_options(${t} PRIVATE -Wall -Wextra -Werror ${XBIKE_FUZZ_FLAGS})
  target_link_options(${t} PRIVATE -fsanitize=fuzzer,address,undefined)
endforeach()
target_sources(fuzz_journal PRIVATE ${XBIKE_STORE_CODEC}/store_codec.cpp)
target_include_directories(fuzz_journal PRIVATE ${XBIKE_STORE_CODEC})
