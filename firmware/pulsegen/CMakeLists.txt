cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_pulsegen LANGUAGES C CXX)

# Parser and schedule: plain C++, also built by the host tests in test/.
target_sources(app PRIVATE src/main.cpp src/pg_schedule.cpp src/pg_protocol.cpp)
target_include_directories(app PRIVATE src)
