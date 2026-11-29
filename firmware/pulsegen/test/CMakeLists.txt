cmake_minimum_required(VERSION 3.20)
project(xbike_pulsegen_tests LANGUAGES CXX)

set(PG_SRC ${CMAKE_CURRENT_LIST_DIR}/../src)
set(DOCTEST_DIR ${CMAKE_CURRENT_LIST_DIR}/../../core/test)  # contains third_party/doctest.h

set(FLAGS -Wall -Wextra -Werror -Wconversion -fsanitize=address,undefined -fno-sanitize-recover=all
    -fno-omit-frame-pointer -O1 -g)
add_executable(pulsegen_tests main.cpp test_schedule.cpp test_protocol.cpp ${PG_SRC}/pg_schedule.cpp
               ${PG_SRC}/pg_protocol.cpp)
target_include_directories(pulsegen_tests PRIVATE ${PG_SRC} ${DOCTEST_DIR})
target_compile_features(pulsegen_tests PRIVATE cxx_std_17)
target_compile_options(pulsegen_tests PRIVATE ${FLAGS})
target_link_options(pulsegen_tests PRIVATE ${FLAGS})

enable_testing()
add_test(NAME unit COMMAND pulsegen_tests)
# The logic files must stay free of Zephyr (and of anything but the standard headers).
add_test(NAME no_zephyr_includes
  COMMAND sh -c "! grep -nE '#include *[<\"](zephyr|kernel|nrf)' ${PG_SRC}/pg_*.h ${PG_SRC}/pg_*.cpp")
