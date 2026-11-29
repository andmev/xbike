#pragma once
// SoC-specific half of the `power` adapter (FW2.5). power_nrf.cpp is portable (devicetree + Zephyr
// drivers) so the native_sim tests run it unchanged; what only exists on the nRF52840 sits behind
// these functions: power_hw_nrf.cpp on the board, a fake in tests/power.
//
// P0.14 is not here on purpose: it is held LOW by the devicetree gpio-hog (both builds) and, on the
// board, by an EARLY init function in power_hw_nrf.cpp that runs before any driver.

namespace xbike::app::power_hw {

// Puts the unused external QSPI flash into deep power-down (5.6). 0 or -errno. Idempotent.
int flash_deep_power_down();

// True while USB VBUS is in the valid range. Works without the USB stack (release build).
bool vbus_present();

// LEDs off, the reed pin disconnected (reed_pin_off), every GPIO wake (SENSE) source cleared,
// System OFF. Afterwards only RESET or VBUS wakes the chip (both start a fresh boot). Interrupts
// are locked from the first line.
[[noreturn]] void system_off();

// Portable (power_off_pins.cpp, tested in tests/power), called by system_off(): the reed pin
// (devicetree `xbike_reed`) without interrupt, pull or input buffer, so the device's own reed
// pull-up draws nothing in System OFF even with the magnet resting on the reed.
void reed_pin_off();

} // namespace xbike::app::power_hw
