# The stricter warning set for our own C++, included by core/CMakeLists.txt and app/CMakeLists.txt.
# The core (no Zephyr headers) gets all of them, with -Werror, in the host builds and the firmware build.
set(XBIKE_STRICT_WARNINGS -Wshadow -Wdouble-promotion -Wformat=2 -Wundef -Wcast-align -Wnull-dereference
    -Wimplicit-fallthrough)
# The app's sources include Zephyr and nrfx headers, which are not system headers in the Zephyr build:
# with the SDK's GCC, -Wcast-align (cbprintf_cxx.h, sys/util.h, nrfx HAL), -Wundef (CMSIS core_m,
# logging/log.h, rtio, pm) and -Wshadow (bluetooth/addr.h) fire hundreds of times in those headers and
# never in our code (R3, NCS v3.4.2). So the app gets the rest, which are clean.
set(XBIKE_APP_WARNINGS -Wdouble-promotion -Wformat=2 -Wnull-dereference -Wimplicit-fallthrough)
