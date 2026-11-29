#pragma once
// Restart into the UF2 bootloader (docs/firmware-architecture.md 5.5). Shared by every way in: the
// both-buttons gesture (the core's EnterBootloader command, all builds including release) and the
// 1200 baud touch over USB (usb_bootloader_touch.cpp, debug-class builds only). No USB stack needed.
//
// Posts: nothing.
// Executes (on the app thread, through Adapters::enter_bootloader): EnterBootloader. The core sent
//   DisplayPower{Off} (D14) and the journal record; this drops the Bluetooth links, writes 0x57
//   (DFU_MAGIC_UF2_RESET) to POWER.GPREGRET and resets. Does not return.
namespace xbike::app {

[[noreturn]] void enter_uf2_bootloader();

} // namespace xbike::app
