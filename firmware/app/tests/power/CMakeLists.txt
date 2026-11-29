# L2 test of the power and led adapters on native_sim (FW2.5): the real power_nrf.cpp and
# led_gpio.cpp against adc_emul and gpio_emul; power_hw (VBUS, QSPI flash, System OFF) is faked.
cmake_minimum_required(VERSION 3.20.0)
set(XBIKE_APP ${CMAKE_CURRENT_LIST_DIR}/../..)
# The "xbike,reed" binding (the reed node of app.overlay) lives in firmware/app/dts/bindings.
list(APPEND DTS_ROOT ${XBIKE_APP})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xbike_app_power_test LANGUAGES C CXX)

target_sources(app PRIVATE
  src/main.cpp
  src/power_hw_fake.cpp
  ${XBIKE_APP}/src/adapters/power_off_pins.cpp
  ${XBIKE_APP}/src/event_queue.cpp
  ${XBIKE_APP}/src/adapters/power_nrf.cpp
  ${XBIKE_APP}/src/adapters/led_gpio.cpp
)
target_include_directories(app PRIVATE ${XBIKE_APP}/src)
target_include_directories(app PRIVATE ${XBIKE_APP}/../core/include)
