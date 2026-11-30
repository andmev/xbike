# The stricter warning set for our own C++ (the core and the app's sources), included by
# core/CMakeLists.txt and app/CMakeLists.txt. Clang (host tests, fuzzers, lint) and the Zephyr SDK's GCC
# (firmware) both accept every flag; Zephyr's own sources are other targets and do not get them.
set(XBIKE_STRICT_WARNINGS -Wshadow -Wdouble-promotion -Wformat=2 -Wundef -Wcast-align -Wnull-dereference
    -Wimplicit-fallthrough)
