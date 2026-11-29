# Low-power design, GPIO wake, reed input and LiPo measurement on Seeed XIAO nRF52840 (Zephyr / nRF Connect SDK)

Research date: 29 November 2026. Board: XIAO nRF52840 (non-Sense), 1S 1500 mAh LiPo with PCM on the BAT pads, reed line shared with a console on 2×AAA.

Legend: **[V]** = verified in the linked source during this research. **[I]** = inference or prior knowledge, not confirmed by a fetched source. **(pre-2023)** = old source. Zephyr source facts were read from `main` on 29 Nov 2026; the NCS version in use may differ slightly.

Cross-reference: `toolchain_board.md` in this folder already covers the board devicetree, partitions and bootloader. This file only repeats what matters for power.

---

## 1. Sleep currents on the XIAO nRF52840 and what adds leakage

### Takeaway
With the QSPI flash in deep power-down, USB and UART off and sense-based GPIO, community PPK2 measurements converge on about 1.0–1.3 µA in System OFF and 2.7–3.4 µA in System ON idle at the 3V3 pin, and about 2.4 µA / 5.4 µA when fed at the BAT pads (the LDO adds roughly 2.5 µA). The three traps that cost 10 µA to 1 mA are the P25Q16H flash left awake, the default USB CDC console, and edge interrupts on a GPIOTE IN channel.

### Cited Findings

Chip floor (Nordic product specification, typical values):
- [V] System OFF, no RAM retention, wake on reset: 0.40 µA. System OFF with full 256 kB RAM retention: 1.86 µA. System OFF wake on LPCOMP: 0.86 µA. — [nRF52840 PS, sleep current table](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)
- [V] System ON, full RAM retention, wake on any event: 2.35 µA; same with wake on RTC (LFRC): 3.16 µA; no RAM retention + RTC: 1.50 µA; with power-fail comparator enabled: 2.35 µA (no extra cost). — [same](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)
- [V] System ON, full RAM retention, wake on GPIOTE input in event mode: **17.37 µA**; wake on GPIOTE PORT event: **2.36 µA**. — [same](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)

Board measurements, Zephyr:
- [V] daCoder, PPK2, Zephyr 3.2/3.3, plain XIAO nRF52840, step table (May 2023): start 190 µA idle / 186 µA System OFF → flash enabled on spi3: 570 / 41 µA → `CONFIG_PM_DEVICE=y`: 566 / 1.0 µA → flash moved to spi2: 22 / 1.0 µA → sense interrupts instead of GPIOTE: 11.5 / 1.0 µA. — [Seeed forum, Low power with XIAO nRF52840 on Zephyr](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Same author, June 2023, flash handled by a custom DPD module: **2.65 µA idle, 0.92 µA System OFF**. — [same thread](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Same author, 1 Aug 2025, updated code on **NCS v3.0.2 / Zephyr 4.0.99**, PPK2 at 3.3 V on the **3V3 pin**: **3.39 µA idle** (thread blocked on a semaphore), **1.24 µA System OFF**. He confirms all his numbers were taken at 3.3 V, not at the battery pads, and says to disconnect the debugger before measuring. — [same thread](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Third-party repeats in the same thread: 3.38 µA idle / 1.34 µA deep sleep (June 2024, previously ~1 mA idle); 300 µA → 25 µA (Dec 2024); one user still at ~500 µA after the change and with a board that stopped flashing over USB (Sept 2025). — [same thread](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Kconfig set used by a working NCS 2.7.0 setup (Sept 2024): `CONFIG_LOG=n`, `CONFIG_SERIAL=n`, `CONFIG_CONSOLE=n`, `CONFIG_USB_DEVICE_STACK=n`, `CONFIG_PM_DEVICE=y`; devicetree `sense-edge-mask = <0xffffffff>` on `&gpio0` and `&gpio1`; `&qspi { pinctrl-1 = <&qspi_default>; }` with the comment "Do not change the pins during sleep otherwise a 6mA consumption happens"; flash suspended with `pm_device_action_run(dev, PM_DEVICE_ACTION_SUSPEND)`. The 2025 update adds `CONFIG_POWEROFF=y`, `CONFIG_FLASH=y`, and notes that `CONFIG_PM` is no longer used on nRF52840. — [same thread](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Tomas McGuinness blog (2 Jan 2025, XIAO nRF52840, PPK2, Zigbee not Thread): idle `k_sleep(K_FOREVER)` 261 µA before fixes; System OFF 2.3 µA; QSPI flash shut down → 3 µA idle; ADC read every 30 s 3.26 µA; Zigbee sleepy device 15–25 µA average, 40 µA at full TX power. Two simple always-on voltage dividers on his own inputs more than doubled consumption (>600 µA) until he gated them from a GPIO. — [tomasmcguinness.com](https://tomasmcguinness.com/2025/01/02/more-adventures-in-nrf52840-power-consumption/)

Board measurements at the BAT pads (Arduino core, but the hardware path is the same):
- [V] msfujino, PPK2 feeding 3.6 V into the **BAT pad** (Aug 2023): **System OFF 2.4 µA, light sleep (System ON, RTOS delay) 5.4 µA**; figures include the on-board 3.3 V LDO, whose quiescent current he gives as 2.5 µA. Across 3 boards System OFF varied very little; light sleep varied by nearly 1 µA. — [Seeed forum, Sleep current deep vs light sleep](https://forum.seeedstudio.com/t/sleep-current-of-xiao-nrf52840-deep-sleep-vs-light-sleep/271841)
- [V] Another user (Feb 2026), multimeter in series at the BAT pads: about 2.5 µA in System OFF; a WS2812 LED left on the 3V3 pin raised it to 338 µA. — [same thread](https://forum.seeedstudio.com/t/sleep-current-of-xiao-nrf52840-deep-sleep-vs-light-sleep/271841)
- [V] Quoted in the Zephyr thread from a linked topic: the 3V3 pin is the lowest-power feed, the battery path adds about 2 µA, and USB-C powered adds about 750 µA (charger IC). — [Seeed forum](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Seeed's own claim: "Standby power consumption is less than 5μA", with no test conditions. — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)

QSPI flash (P25Q16H):
- [V] DevZone: System OFF on a XIAO measured 10.76 µA average (PPK2); after disabling/sleeping the QSPI flash, 500 nA. The user attributes the difference to the flash. Thread is community-only and marked "Not Answered". — [DevZone 117629](https://devzone.nordicsemi.com/f/nordic-q-a/117629/high-power-consumption-in-system-off-mode-using-xiao-nrf52840-ble)
- [V] Forum summary (Nov 2025): flash asleep but not in deep power-down costs about 26 µA. — [Seeed forum, Realistic expectations of sleep currents](https://forum.seeedstudio.com/t/realistic-expectations-of-sleep-currents-on-xiao-nrf52840-help/294652)
- [V] Zephyr board file: `p25q16h@0`, `compatible = "nordic,qspi-nor"`, `has-dpd`, `t-enter-dpd = <3000>`, `t-exit-dpd = <8000>`, node enabled by default. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] Zephyr `nrf_qspi_nor.c`: DPD entry (`SPI_NOR_CMD_DPD`) exists only under `CONFIG_PM_DEVICE` and only when `has-dpd` is set; it runs on `PM_DEVICE_ACTION_SUSPEND`. The driver wraps every flash operation in `pm_device_runtime_get()` / `pm_device_runtime_put_async()`, so with device runtime PM enabled the chip is suspended automatically after a dwell time. The `t-enter-dpd` / `t-exit-dpd` values are divided by `NSEC_PER_USEC`, i.e. they are nanoseconds (3 µs / 8 µs). At init the driver always tries to exit DPD, because a previous image may have left the chip there. — [nrf_qspi_nor.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/flash/nrf_qspi_nor.c)
- [V] Seeed's Arduino low-power demo sends raw command 0xB9 to the flash, checks that the JEDEC ID no longer reads, then calls `sd_power_system_off()`. — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)

Console, USB, DCDC, LEDs:
- [V] Board defconfig sets `CONFIG_SERIAL=y`, `CONFIG_CONSOLE=y`; `Kconfig.defconfig` sources `boards/common/usb/Kconfig.cdc_acm_serial.defconfig`, so the default console is USB CDC ACM. `&uart0`, `&usbd`, `&pwm0`, `&adc`, `&i2c1`, `&spi2` are all `status = "okay"`. — [xiao_ble_defconfig](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_defconfig), [Kconfig.defconfig](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/Kconfig.defconfig), [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] DCDC: the board devicetree sets `&reg1 { regulator-initial-mode = <NRF5X_REG_MODE_DCDC>; }` and `&reg0 { status = "okay"; }`; the nRF52 SoC init calls `nrf_power_dcdcen_set(NRF_POWER, true)` when that mode is selected. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [soc/nordic/nrf52/soc.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/soc/nordic/nrf52/soc.c)
- [V] LEDs: red P0.26, green P0.30, blue P0.06, all active low; `pwm_led0` uses `pwm0` whose pinctrl routes `PWM_OUT0` to **P0.17**. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [xiao_ble-pinctrl.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble-pinctrl.dtsi)
- [V] Seeed: P0.17 is the charge indicator line (LOW while charging, lights the CHG LED; HIGH when not charging or full). — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] One user's idle LED test: blue LED on ≈ 300 µA, off 3.9 µA. — [tomasmcguinness.com](https://tomasmcguinness.com/2025/01/02/more-adventures-in-nrf52840-power-consumption/)

Charger and battery divider:
- [V] TI BQ25101 datasheet: battery leakage into OUT with VIN = 0 is 75 nA max (50 nA over 0–85 °C); standby current into IN is 125 µA. — [TI BQ25101 datasheet](https://www.ti.com/document-viewer/BQ25101/datasheet/pin_configuration_and_functions)
- [V] Battery divider is 1 MΩ / 510 kΩ between VBAT, P0.31 and P0.14 (measured 999 kΩ / 508 kΩ); with P0.14 LOW it draws about 2.3 µA continuously. — [Seeed forum, Battery voltage reading circuit increases sleep current (Nov 2023)](https://forum.seeedstudio.com/t/xiao-nrf52840-battery-voltage-reading-circuit-increases-sleep-current/273177)

### Inferences
- [I] Expected budget at the BAT pads for this project, best case: chip System ON idle with RTC ≈ 3 µA + LDO ≈ 2.5 µA + divider held low ≈ 2.5 µA + charger leakage < 0.1 µA + flash in DPD ≈ 1 µA or less ≈ **8–9 µA System ON idle; ≈ 3 µA in System OFF without the divider, ≈ 5.5 µA with P0.14 held low.** These are sums of separately reported numbers, not one measurement.
- [I] The DCDC inductor must be fitted on the XIAO, because the upstream board file enables DCDC on REG1 and thousands of boards boot with it; a board without the inductor would not run with DCDCEN set. Not confirmed from the schematic in this research.
- [I] DCDC only matters while the radio/CPU is active; in sleep the chip uses its low-power regulator either way, so DCDC does not change the µA sleep figures.
- [I] If the QSPI node is set to `status = "disabled"`, nothing sends 0xB9, and the chip sits in standby (the ~10 µA case from DevZone 117629, or up to 26 µA). Two workable options: (a) keep the node enabled with `CONFIG_PM_DEVICE=y` and suspend it once at boot (or enable `CONFIG_PM_DEVICE_RUNTIME` and let the driver do it), keeping QSPI pins unchanged in the sleep pinctrl state; (b) disable the node and bit-bang/SPIM a single 0xB9 with CS at boot. Option (a) is what the 2024–2025 forum code does.
- [I] Because `pwm0` drives P0.17 in the default board devicetree, enabling `CONFIG_PWM` would make the nRF drive the charger's status/LED line. To read charge status on P0.17, disable `&pwm0` (or re-route it) in the overlay and configure P0.17 as input. Derived from the two verified facts above; not seen stated anywhere.
- [I] `CONFIG_SERIAL=n` removes UARTE and CDC ACM in one go; a UARTE RX left enabled keeps HFCLK running and costs several hundred µA (consistent with the 190–570 µA "before" numbers, but not separately measured in the sources).

### Gaps
- No measurement found of a XIAO at the BAT pads running **Zephyr with BLE advertising at 1 s** or as a **Thread sleepy end device**. Only Zigbee (15–25 µA) and Arduino/Bluefruit figures exist.
- The 3.3 V LDO part number and its datasheet quiescent current were not confirmed from the schematic; the 2.5 µA figure is a forum statement.
- P25Q16H datasheet standby and DPD currents were not fetched; only board-level deltas are cited.
- The kongmunist "sub-microamp" Medium article returned HTTP 403 and was not read.
- Must be measured on the real board: BAT-pad current in (1) System OFF, (2) System ON idle, (3) advertising, (4) connected, (5) Thread SED, each with P0.14 low and with the flash confirmed in DPD.

---

## 2. GPIO wake on nRF52840 in Zephyr

### Takeaway
In Zephyr's nRF GPIO driver an edge interrupt allocates a GPIOTE IN channel (17.37 µA class in System ON) unless the pin is listed in the port's `sense-edge-mask`; level interrupts and masked pins use SENSE + PORT event (2.36 µA class). Wake from System OFF is a reset: configure a level interrupt whose active level is the opposite of the pin's present level, call `sys_poweroff()`, and read `hwinfo_get_reset_cause()` on the next boot.

### Cited Findings
- [V] Driver logic: for `GPIO_INT_MODE_LEVEL` the trigger is `NRFX_GPIOTE_TRIGGER_LOW/HIGH`; for edge mode it is `HITOLO/LOTOHI/TOGGLE`. "If edge mode is to be used and pin is not configured to use sense for edge use IN event": a GPIOTE channel is allocated only when the pin is not in `edge_sense`, the mode is edge, and the pin is an input. Otherwise any previously allocated channel is freed and the PORT/sense path is used. — [gpio_nrfx.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/gpio/gpio_nrfx.c)
- [V] Binding: `sense-edge-mask` = "Mask of pins that use the GPIO sense mechanism for edge detection. Pins not included in the mask use GPIOTE channels in the event mode." There is also a boolean `latch-detect` = "Enable latch detect mode for this GPIO port", which the driver applies with `nrf_gpio_port_detect_latch_set()` on every interrupt configure. — [nordic,nrf-gpio.yaml](https://github.com/zephyrproject-rtos/zephyr/blob/main/dts/bindings/gpio/nordic,nrf-gpio.yaml), [gpio_nrfx.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/gpio/gpio_nrfx.c)
- [V] Cost of the two paths: 17.37 µA (GPIOTE IN event) vs 2.36 µA (PORT event), System ON with full RAM retention. — [nRF52840 PS](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)
- [V] Community confirmation: edge triggering through the Zephyr GPIO API raised idle to about 17 µA; adding `sense-edge-mask` on the gpio node made about a 10 µA difference on an nRF52 DK; the daCoder table shows 22 µA → 11.5 µA from the same change on the XIAO. — [DevZone 126130](https://devzone.nordicsemi.com/f/nordic-q-a/126130/can-t-reach-low-power-with-zephyr-s-gpio-api), [DevZone 83414](https://devzone.nordicsemi.com/f/nordic-q-a/83414/interrupt-with-gpio-port-event-on-zephyr), [Seeed forum](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] Zephyr System OFF sample (`samples/boards/nordic/system_off`): `prj.conf` = `CONFIG_PM_DEVICE=y`, `CONFIG_GPIO=y`, `CONFIG_CRC=y`, `CONFIG_POWEROFF=y`, `CONFIG_HWINFO=y`. Flow: `hwinfo_get_reset_cause()` → print cause (`RESET_LOW_POWER_WAKE` = "Wakeup from System OFF by GPIO") → `gpio_pin_configure_dt(&sw0, GPIO_INPUT)` → `gpio_pin_interrupt_configure_dt(&sw0, GPIO_INT_LEVEL_ACTIVE)` → suspend console with `pm_device_action_run(cons, PM_DEVICE_ACTION_SUSPEND)` → `hwinfo_clear_reset_cause()` → `sys_poweroff()`. Options: `CONFIG_APP_USE_RETAINED_MEM` (boot/off counters and uptime in a checksummed retained RAM struct; "RAM is configured to keep the containing section powered while in system-off mode"), `CONFIG_GPIO_WAKEUP_ENABLE` (default y), `CONFIG_LPCOMP_WAKEUP_ENABLE`, `CONFIG_GRTC_WAKEUP_ENABLE` (GRTC exists on nRF54, not nRF52). An `nrf52840dk_nrf52840.overlay` exists in the sample's `boards/`. — [system_off sample](https://github.com/zephyrproject-rtos/zephyr/tree/main/samples/boards/nordic/system_off)
- [V] `z_sys_poweroff()` on nRF52: disables retention for all RAM blocks (when `CONFIG_HAS_NORDIC_RAM_CTRL`), then re-applies the devicetree retained-memory configuration (`CONFIG_RETAINED_MEM_NRF_RAM_CTRL`, best effort), then `nrf_power_system_off(NRF_POWER)`. — [soc/nordic/common/poweroff.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/soc/nordic/common/poweroff.c)
- [V] `hwinfo_nrf.c` mapping: RESETREAS OFF → `RESET_LOW_POWER_WAKE`; LPCOMP and NFC → `RESET_LOW_POWER_WAKE`; VBUS → `RESET_POR`; RESETPIN → `RESET_PIN`; DOG → `RESET_WATCHDOG`; LOCKUP → `RESET_CPU_LOCKUP`; SREQ → `RESET_SOFTWARE`; DIF → `RESET_DEBUG`. — [hwinfo_nrf.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/hwinfo/hwinfo_nrf.c)
- [V] Zephyr has a `nordic,nrf-gpregret` retained-memory binding ("Nordic GPREGRET (General Purpose Register Retention) device"). — [nordic,nrf-gpregret.yaml](https://github.com/zephyrproject-rtos/zephyr/blob/main/dts/bindings/retained_mem/nordic,nrf-gpregret.yaml)
- [V] RAM retention in System OFF is not free: 0.40 µA without, 1.86 µA with full 256 kB retained. — [nRF52840 PS](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)
- [V] A Sense-board user reported that the device "also woke immediately" from System OFF when an IMU interrupt line was already at the active level. — [Seeed forum](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)

### Inferences
- [I] Wake-immediately loop: SENSE is level-based, so if the reed happens to be closed when the bike stops (magnet parked at the switch) and the pin is armed with sense-low, DETECT is already asserted and System OFF exits at once. Before `sys_poweroff()`, read the pin and arm the opposite level (`GPIO_INT_LEVEL_HIGH` if the pin reads low, `GPIO_INT_LEVEL_LOW` if it reads high). The first pedal movement then produces a transition either way.
- [I] For a tiny amount of state across System OFF (last knob level, error counter, "shut down for low battery" flag) the two GPREGRET registers (8 bits each on nRF52840) cost no extra current; retaining a RAM section costs a fraction of the 1.46 µA full-RAM delta. Anything that must survive a battery swap belongs in settings/NVS instead.
- [I] With `sense-edge-mask`, nrfx emulates edges by flipping the SENSE polarity inside the PORT ISR. A pulse shorter than the ISR latency can be missed and bounce generates extra PORT events; neither matters for a reed that closes for milliseconds once per pedal revolution, as long as the firmware debounces.
- [I] `latch-detect` (LATCH register / DETECTMODE = LDETECT) keeps a record of which pin fired even if the level has gone away again; it is not needed for a single wake pin.
- [I] The reset after System OFF wake restarts Zephyr from scratch (boot of roughly tens of ms plus LFXO start), so the first reed pulse is consumed as the wake event and its timestamp is lost; cadence output should start from the second pulse.

### Gaps
- The measured cost of a GPIOTE IN channel on the XIAO specifically (the 22 → 11.5 µA step is the only board-level data point, on Zephyr 3.2).
- Whether the NCS version in use (3.x) still needs `sense-edge-mask` in the overlay, or whether the XIAO board file sets it — the upstream board dtsi read here does not set it, so the overlay must.
- Exact Zephyr boot-to-main time after System OFF wake on this board: measure with a scope or pin toggle.

---

## 3. Reed switch shared with the console MCU (2×AAA)

### Takeaway
Reed bounce is short (datasheets give 0.3–0.5 ms maximum bounce, plus up to about 1 ms of settling), and the bike's reed closes once per pedal revolution, so a first-edge timestamp plus a lockout of a few tens of ms is safe. The 32768 Hz RTC gives 30.5 µs resolution, which is about 32 times finer than the 1/1024 s unit of the cycling cadence characteristic. The real risk is electrical: the tap must not load, back-power, or be back-powered by the console.

### Cited Findings
- [V] Reed bounce: Standex/OKI ORD211 and ORD324 datasheets list bounce time 0.3 ms max; another part 0.5 ms max; Coto RI-60 typical 0.035 ms. Operate time is specified separately (0.25 ms typical for small parts, up to 3.5 ms max for slow ones) and usually excludes bounce. — [Standex/OKI switch catalogue](https://standexelectronics.com/fileadmin/meder/pdf/en/Products/oki_switches.pdf), [ORD324 datasheet](https://static6.arrow.com/aropdfconversion/5a3ad0b77c3af4adea0826a235f49f0ff9cb2df8/datasheetreedswitchseriesord324.pdf)
- [V] After the last bounce, "dynamic noise" (contact resistance ringing) settles "usually within 1/2 ms to 1 ms" and is not counted in bounce time; bounce shrinks with higher switched current (near zero above ~100 mA), so a µA-level logic load sees the worst case. — [Coto reed switch application note](https://cototechnology.com/library/appnote/reed-switch-tech-app-info.pdf)
- [V] Nordic's absolute-maximum rule for a GPIO is VDD + 0.3 V; DevZone threads state that with VDD at 0 V a voltage on a pin feeds the chip through the pin's ESD diodes so it "will actually not be powered off", and the usual advice is to isolate or to make sure external drivers are low/floating when the nRF is unpowered. — [DevZone 83945](https://devzone.nordicsemi.com/f/nordic-q-a/83945/potential-risks-if-voltage-is-applied-to-a-gpio-pin-when-the-chip-is-not-powered-vdd-0-0v), [DevZone 120874](https://devzone.nordicsemi.com/f/nordic-q-a/120874/nrf52840-accidental-back-powering-by-applying-voltage-to-gpio-pin-when-power-is-off/532253)
- [V] Always-on resistive paths are expensive at this scale: two plain dividers raised one XIAO project from ~300 µA to >600 µA. — [tomasmcguinness.com](https://tomasmcguinness.com/2025/01/02/more-adventures-in-nrf52840-power-consumption/)
- [V] Project fact (measured 26 Nov 2026, from project memory): the red 2-pin connector is the flywheel reed, open = OL, closed ≈ 2.6 Ω, **once per pedal revolution**. — project memory `xbike-hardware-facts.md` (no URL)

### Inferences
- [I] Voltage compatibility: fresh alkaline 2×AAA is at most about 3.2 V, the XIAO rail is 3.3 V, so the console's pulled-up line stays below VDD + 0.3 V while the nRF is powered. The dangerous states are (a) XIAO unpowered or in brown-out with the console still pulling the line to ~3 V, and (b) XIAO powered with an nRF pull-up while the console's batteries are removed (the nRF would feed the console MCU through its pin diode).
- [I] Series resistor: 1 kΩ limits fault current from a stiff 3 V source to about 3 mA, which is a protection value, not a leakage value. Since the input is CMOS (pin capacitance of a few pF) and pulses are milliseconds long, a much larger series resistor (47–100 kΩ) costs nothing in signal and limits back-power current into an unpowered nRF to tens of µA (further limited by the console's own pull-up, whose value is unknown). Add a small capacitor to ground on the nRF side only if measurement shows noise; it also slows edges for the console only by R_console_pullup × C, so keep it at the nRF side of the series resistor.
- [I] Pull choice: with the console powered, its pull-up defines the high level, so the nRF input should have **no internal pull** (the nRF internal pull-up is on the order of 13 kΩ and would dominate the line and source current into the console). If the console removes its pull-up when asleep or its batteries are out, the line floats; a floating CMOS input causes extra supply current and spurious wakes. A 1 MΩ external pull-up to the nRF's 3.3 V fixes that at a cost of 3.3 µA only while the reed is closed, and injects at most a few µA into a dead console.
- [I] Debounce strategy that fits these numbers: interrupt on the closing (falling) edge, take the timestamp in the ISR first thing, then ignore the pin for a lockout window. Pedal cadence tops out near 150–180 rpm (period ≥ 330 ms), so a lockout of 20–50 ms is far above bounce (≤ ~1.5 ms including settling) and far below the shortest real period. Optionally re-sample after ~2 ms and require the pin still low (minimum-low-time check) to reject EMI spikes picked up on the long sensor cable. With sense-level interrupts the natural pattern is: sense-low fires → timestamp → disable interrupt → after lockout, arm sense-high (wait for release) → then arm sense-low again.
- [I] Timestamp sources: `k_cycle_get_32()` and `k_uptime_ticks()` on nRF52 come from the RTC1 counter at 32768 Hz (30.5 µs per count) when `CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768` (the nRF default with tickless kernel). Accuracy over one pedal revolution is set by the LF crystal (tens of ppm), negligible here. The dominant error is ISR latency jitter: the BLE/802.15.4 link-layer ISRs can delay a GPIO ISR by up to a few hundred µs.
- [I] Needed accuracy: the CSC "last crank event time" unit is 1/1024 s = 977 µs, so 30.5 µs + a few hundred µs of jitter is below one unit. For a coast-down estimate from successive intervals T1, T2 (deceleration ∝ (1/T2 − 1/T1) / mean T), the signal is the difference between intervals; at 60 rpm with a 1 % difference per revolution that is 10 ms, so ±60 µs quantization gives about 0.6 % error and ±300 µs jitter about 3 % per pair. Fitting a line through many pulses of a multi-second coast-down averages this down. Earlier project analysis (commits "Spin-down analysis") already relies on long coasts, which is the tolerant case.
- [I] Hardware timestamping (GPIOTE IN → PPI → TIMER capture) removes ISR jitter but needs a GPIOTE IN channel (17 µA class) and a running TIMER on HFCLK (hundreds of µA), and the nRF52 RTC has no capture task. It is only worth enabling temporarily during a calibration coast-down, not in normal riding.
- [I] ESD: the tap adds a cable to a GPIO; the series resistor plus the pin's internal diodes is usually enough indoors; a small TVS/ESD diode array to ground at the connector is cheap insurance if the Y-adapter is plugged and unplugged often.
- [I] Parked-magnet case: if the pedals stop with the reed closed, the console's pull-up conducts continuously from the AAAs (the console designer already accepted this), and a 1 MΩ nRF pull-up adds 3.3 µA on the LiPo side.

### Gaps
- Console side unknown and must be measured: pull-up value and voltage on the sensor line (open-circuit voltage and short-circuit current with a DMM), whether the pull-up stays on when the console display is asleep, and whether the console tolerates the added capacitance and the 1 MΩ to 3.3 V.
- Actual bounce and closed-dwell time of this bike's reed at low and high cadence: capture with a scope or logic analyser (or log edge timestamps from the nRF with debounce disabled).
- nRF52840 GPIO injection-current limit for the protection diodes is not given in the sources found; Nordic only states the VDD + 0.3 V rule.
- Zephyr GPIO ISR latency under an active BLE connection or Thread polling was not found as a published number; measure by toggling a pin in the ISR.

---

## 4. Battery measurement on the XIAO nRF52840

### Takeaway
VBAT reaches AIN7 (P0.31) through a 1 MΩ / 510 kΩ divider whose bottom leg is returned to P0.14; reading requires P0.14 driven LOW, and Seeed warns against driving it HIGH, especially while charging. The upstream Zephyr `xiao_ble` board does not describe the divider, so an overlay with a `voltage-divider` node (io-channel 7, `power-gpios` on P0.14 active low) is needed; the Zephyr battery sample's settings (internal 0.6 V reference, gain 1/6, 40 µs acquisition, oversampling) suit the 338 kΩ source impedance.

### Cited Findings
- [V] Seeed: P0.14 (READ_BAT_ENABLE) enables the reading path; with P0.14 HIGH, P0.31 "may reach the input voltage limit of 3.6V, posing a risk of damaging the P0.31 pin"; read by setting P0.14 LOW; "avoid setting P0.14 HIGH during battery charging". The wiki gives no resistor values. — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] Forum analysis (Nov 2023): divider 1 MΩ / 510 kΩ (measured 999 k / 508 k, VDD 3.277 V). With VBAT 4.2 V and P0.14 HIGH at 3.3 V, P0.31 sits at about 3.604 V, right at VDD + 0.3 V. With P0.14 LOW the pin is about 1.42 V. The divider draws about 2.3 µA with P0.14 LOW. The author drives P0.14 HIGH after reading to save that current "at my own risk"; this contradicts the wiki. — [Seeed forum 273177](https://forum.seeedstudio.com/t/xiao-nrf52840-battery-voltage-reading-circuit-increases-sleep-current/273177), [Seeed forum 272692](https://forum.seeedstudio.com/t/what-is-the-consideration-about-battery-charging-exactly/272692)
- [V] SAADC acquisition time vs maximum source resistance (nRF52840 PS): 3 µs → 10 kΩ, 5 µs → 40 kΩ, 10 µs → 100 kΩ, 15 µs → 200 kΩ, 20 µs → 400 kΩ, 40 µs → 800 kΩ. — [nRF52840 PS, SAADC](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/saadc.html)
- [V] Nordic blog on LiPo measurement **(pre-2023: May 2016)**: internal 0.6 V reference; without an external capacitor use 40 µs acquisition and keep the source resistance within 800 kΩ; with ~10 nF across the lower resistor (Cext ≈ 2.5 pF × 2^12) multi-MΩ dividers and 3 µs acquisition work at 1 sample/s; leakage example 4.2 V / 2.8 MΩ = 1.5 µA. — [Nordic DevZone blog](https://devzone.nordicsemi.com/nordic/nordic-blog/b/blog/posts/measuring-lithium-battery-voltage-with-nrf52)
- [V] DevZone: with too high a source resistance and no capacitor, the SAADC sampling capacitor does not fill in time and readings come out low. — [DevZone 84038](https://devzone.nordicsemi.com/f/nordic-q-a/84038/max-source-resistance-value-of-saadc-in-nrf52840)
- [V] Zephyr battery sample (`samples/boards/nordic/battery`): when a `voltage-divider` node exists it uses `ADC_GAIN_1_6`, `ADC_REF_INTERNAL` (600 mV), `ADC_ACQ_TIME(ADC_ACQ_TIME_MICROSECONDS, 40)`, `oversampling = 4`, `resolution = 14`, and toggles the optional `power-gpios` around measurement. Its example curve is deliberately crude: 100 % at 3.95 V, 6.25 % at 3.55 V, 0 % at 3.10 V, from one observed discharge ("15/16 of life goes between 3.95 and 3.55 V"). The sample has no `boards/` overlays at all, so nothing for `xiao_ble`. — [battery.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/samples/boards/nordic/battery/src/battery.c), [main.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/samples/boards/nordic/battery/src/main.c)
- [V] The `voltage-divider` binding exists (`dts/bindings/iio/afe/voltage-divider.yaml`, "Description for a voltage divider, with optional ability to measure resistance of the upper leg"); the upstream `xiao_ble` board files contain no vbatt/voltage-divider node and no charger node. — [voltage-divider.yaml](https://github.com/zephyrproject-rtos/zephyr/blob/main/dts/bindings/iio/afe/voltage-divider.yaml), [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] Charge current: Seeed text says P0.13 as high-impedance input = about 50 mA, P0.13 driven LOW = about 100 mA (constant-current phase). The wiki's own example code instead drives P0.13 HIGH for the low current, an inconsistency. The wiki names the charger BQ25101 in the spec table and BQ25100 in an FAQ. — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] Charge status: P0.17 LOW while charging, HIGH when not charging or full. — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] OCV-to-SoC sample points for a standard LiPo (rested cell, 25 °C): 4.20 V 100 %, 4.15 V 95 %, 4.10 V 90 %, 4.05 V 84 %, 4.00 V 78 %, 3.95 V 72 %; the cell should rest unloaded for 30 minutes or more before OCV is valid. — [applied-ee fuel gauging notes](https://applied-ee.github.io/embedded/docs/power-battery/li-ion-integration/fuel-gauging-and-soc/)
- [V] Power-fail comparator: when POFWARN is enabled and the supply is below the threshold, NVMC flash writes are blocked; it stays blocked while the voltage is low regardless of clearing the event. nRF52840 erratum 242: NVMC operations during POFWARN can hang the CPU; workaround is to disable POFWARN around writes and never start a write/erase once POFWARN has fired. — [DevZone 106440](https://devzone.nordicsemi.com/f/nordic-q-a/106440/ncs-pof-power-fail-comparator), [nRF52840 erratum 242](https://infocenter.nordicsemi.com/topic/errata_nRF52840_Rev2/ERR/nRF52840/Rev2/latest/anomaly_840_242.html)
- [V] The power-fail comparator costs nothing measurable in System ON sleep (2.35 µA with or without). — [nRF52840 PS](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/_tmp/nrf52840/autodita/current/parameters.i_sleep.html)
- [V] A VBUS-triggered wake is reported by Zephyr hwinfo as `RESET_POR` (RESETREAS VBUS bit). — [hwinfo_nrf.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/hwinfo/hwinfo_nrf.c)

### Inferences
- [I] Numbers for this divider: scale factor (1000 + 510) / 510 = 2.961; pin voltage 1.419 V at 4.20 V, 1.25 V at 3.70 V, 1.01 V at 3.00 V; source impedance seen by the SAADC = 1 MΩ ∥ 510 kΩ ≈ 338 kΩ, inside the 400 kΩ / 20 µs row and comfortably inside 800 kΩ / 40 µs. Divider current = VBAT / 1.51 MΩ = 2.8 µA at 4.2 V, 2.45 µA at 3.7 V (matches the forum's ~2.3 µA).
- [I] Gain choice: gain 1/6 gives a 3.6 V full scale, so the 1.0–1.42 V signal uses under 40 % of the range. Gain 1/3 (1.8 V full scale) doubles resolution and still has headroom at 4.2 V (even at a 4.35 V charger overshoot the pin is 1.47 V). With 12-bit + 4–8× oversampling either works; expected overall accuracy is limited by resistor tolerance and the internal reference to a few percent (about ±50–100 mV at the battery) unless calibrated once against a DMM.
- [I] P0.14 handling, safest policy: drive P0.14 LOW once at boot and **leave it LOW forever**, including in System OFF (GPIO output state is retained in System OFF). Cost ≈ 2.5 µA. Do not use high-impedance as "off": with P0.14 floating, P0.31 rises to VBAT through 1 MΩ (above VDD + 0.3 V for a full cell), held only by the pin's protection diode at under 1 µA. Driving HIGH puts the pin at ~3.6 V on a full cell, the exact case Seeed warns about. With the divider permanently enabled there is no settling delay to wait for; if it is ever gated, the settling time is set by 338 kΩ × pin/sample capacitance (microseconds) unless an external capacitor is added (10 nF → about 3.4 ms time constant, wait ≥ 20 ms).
- [I] Example overlay shape (to be validated at build time): `vbatt { compatible = "voltage-divider"; io-channels = <&adc 7>; output-ohms = <510000>; full-ohms = <1510000>; power-gpios = <&gpio0 14 GPIO_ACTIVE_LOW>; };` plus a `zephyr,user`/gpio node for P0.13 and P0.17, and `&pwm0 { status = "disabled"; }` so P0.17 is free.
- [I] Load sag: measure when the radio is idle (right after a connection event or in the sleep phase), not during TX; a 1500 mAh pouch cell with PCM has roughly 100–200 mΩ total series resistance, so a 10–15 mA radio burst sags only 1–3 mV — negligible here. Sag matters only with a nearly empty or cold cell.
- [I] Battery Service: report `0x2A19` Battery Level (0–100 %) from a filtered OCV lookup (median of several samples, update at most every few minutes, add hysteresis so the value never rises while discharging and not on USB). Zephyr's `bt_bas_set_battery_level()` is the usual call (not re-verified here).
- [I] USB/charging detection: USB presence via the nRF POWER `USBREGSTATUS.VBUSDETECT` bit / USBDETECTED-USBREMOVED events (works without the USB stack); charging via P0.17 LOW. While VBUS is present the OCV table is invalid (the pin shows the charger's CV voltage), so report "charging" or hold the last value.
- [I] Charge time: at 100 mA a 1500 mAh cell needs about 15–18 h, at 50 mA 30 h or more. Select 100 mA (P0.13 LOW) for this cell; 0.07 C is very gentle.
- [I] Over-discharge policy: the project's cell read 3.38 V on 26 Nov 2026, which is near empty by any OCV table. The LDO drops out below roughly 3.4–3.5 V input, after which the 3.3 V rail simply follows the battery; the nRF itself runs down to 1.7 V, so nothing on the board stops the drain before the PCM cut-off (typically 2.5–3.0 V, part-dependent). Firmware should stop the radio and enter System OFF at about 3.3–3.4 V resting (wake only on VBUS), which leaves the PCM threshold as a second line of defence months away at a few µA.
- [I] POFWARN use: set POFCON to 2.7–2.8 V (examples in DevZone 106440 use these) so a sagging rail blocks settings/NVS writes; because of erratum 242, check battery voltage and POFWARN state before starting a write rather than relying on the block alone.

### Gaps
- Whether the BQ2510x on this board has a charge safety timer shorter than the ~15–30 h a 1500 mAh cell needs at 50–100 mA (would end charging early). Check the TI datasheet timer section and observe one full charge.
- Seeed's schematic (v1.2 or later) was not opened; resistor values and the P0.14/P0.31 topology come from forum measurements, the LDO part and CHG LED resistor were not confirmed.
- The actual protection threshold and quiescent current of the PCM on the user's 494251 cell (marking on the PCM IC must be read; DW01-class parts are typically a few µA and ~2.4–2.5 V, unverified).
- A full OCV table below 3.95 V from a primary source was not captured; the Zephyr sample's 3-point curve is the only complete cited one. Best approach: log this cell's own discharge curve once.
- Must be measured: ADC reading vs DMM at two voltages (gain/offset calibration), reading stability with P0.14 permanently low, P0.17 behaviour with no battery / full battery.

---

## 5. Robustness: watchdog, reset reasons, brown-out, storage

### Takeaway
The nRF watchdog in Zephyr keeps running during CPU sleep unless `WDT_OPT_PAUSE_IN_SLEEP` is passed, and reset causes are available through hwinfo, so a "feed from the main loop + log reset reason + count resets in retained memory" pattern is directly supported. The specific danger for this build is a brown-out reboot loop on a nearly empty cell, which firmware must break by checking battery voltage before the radio starts.

### Cited Findings
- [V] `wdt_nrfx.c`: the watchdog runs in sleep unless `WDT_OPT_PAUSE_IN_SLEEP` is given (`if (!(options & WDT_OPT_PAUSE_IN_SLEEP)) behaviour |= NRF_WDT_BEHAVIOUR_RUN_SLEEP_MASK`), and runs while halted by the debugger unless `WDT_OPT_PAUSE_HALTED_BY_DBG` is given. — [wdt_nrfx.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/watchdog/wdt_nrfx.c)
- [V] The XIAO board devicetree provides the alias `watchdog0 = &wdt0`. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] Reset causes exposed by hwinfo on nRF52: pin, watchdog, CPU lockup, software, debug, low-power wake (System OFF GPIO/LPCOMP/NFC), and VBUS as POR. — [hwinfo_nrf.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/hwinfo/hwinfo_nrf.c)
- [V] The System OFF sample shows the retained-counter pattern: validate a CRC-protected retained struct, reset it on `RESET_PIN | RESET_SOFTWARE | RESET_POR | RESET_DEBUG`, increment boot and off counters, and call `hwinfo_clear_reset_cause()` before powering off so the next boot reads a fresh cause. — [system_off sample](https://github.com/zephyrproject-rtos/zephyr/tree/main/samples/boards/nordic/system_off)
- [V] Flash writes under low voltage: POFWARN blocks NVMC writes below the threshold; erratum 242 says NVMC operations during POFWARN can hang the CPU. — [DevZone 106440](https://devzone.nordicsemi.com/f/nordic-q-a/106440/ncs-pof-power-fail-comparator), [nRF52840 erratum 242](https://infocenter.nordicsemi.com/topic/errata_nRF52840_Rev2/ERR/nRF52840/Rev2/latest/anomaly_840_242.html)
- [V] Nordic's Matter template release config enables the watchdog and disables all logging/console backends (already recorded in `toolchain_board.md`). — [prj_release.conf](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/prj_release.conf)

### Inferences
- [I] On nRF52 the WDT cannot be stopped or reconfigured once started and survives soft resets until a power-on/pin/watchdog reset; it does not run in System OFF, and waking from System OFF is a reset, so the application re-arms it at every boot. Use `WDT_OPT_PAUSE_HALTED_BY_DBG` only. Do **not** pass `WDT_OPT_PAUSE_IN_SLEEP`: a firmware that sleeps forever by mistake is exactly the failure to catch. The feed interval must then be shorter than the longest legitimate sleep, so feed from a periodic low-rate work item (e.g. timeout 60–120 s, feed every 20–30 s; each wake costs a few µC, well under 1 µA average).
- [I] Zephyr's task watchdog (`CONFIG_TASK_WDT`) with the hardware WDT as fallback gives per-thread supervision (BLE/Thread work, reed handler) on top of one hardware channel.
- [I] Brown-out on nRF52 has no dedicated RESETREAS bit; a brown-out or first power-up reads as RESETREAS = 0, which Zephyr reports as no flags / POR. Treat "cause == 0" boots as possible brown-outs and count them in a retained variable that survives soft resets (GPREGRET survives everything except power loss and brown-out, so a persistent count needs flash, written only when the battery is healthy).
- [I] Empty-battery boot loop and the fix: on a nearly flat cell the first radio/HFXO burst (10–15 mA) sags the rail, the chip browns out, the cell recovers, and the cycle repeats, each lap draining more. Sequence to avoid it: at boot, before starting BLE/Thread and before any flash write, (1) drive P0.14 low and sample VBAT, (2) if VBAT is under the low threshold and VBUS is absent, arm only the VBUS wake and call `sys_poweroff()` immediately, (3) use hysteresis (e.g. shut down below 3.3 V, resume above 3.5 V or on VBUS). In System OFF the board draws about 2.5–5.5 µA, i.e. about 2–4 mAh per month, so even 30 mAh of remaining charge lasts many months before the PCM trips.
- [I] Hard faults: keep Zephyr's default fatal handler behaviour of rebooting in release builds (`CONFIG_RESET_ON_FATAL_ERROR=y`), store a small fault record (reason, PC) in retained RAM, and log it after reboot. The watchdog covers lock-ups the fault handler cannot.
- [I] Settings storage: Zephyr NVS and the newer ZMS are log-structured and designed to be consistent after power loss mid-write (an interrupted write is discarded at next mount). Wear is a non-issue if writes are event-driven: with a multi-sector settings partition, changing a value a few times per day is several orders of magnitude below the 10,000-cycle flash endurance. Never write on every pedal pulse or on a timer; write on change with a delay (e.g. knob level stable for 30 s).
- [I] Matter/Thread and BLE bonding data live in the same settings partition; a brown-out during commissioning is the worst case, which is another reason to block commissioning below the battery threshold.

### Gaps
- Zephyr documentation pages for task watchdog, retained memory and NVS/ZMS power-loss behaviour were not fetched in this session; the statements above are from prior knowledge and marked [I].
- Whether the nRF52840 WDT keeps counting through a System OFF wake reset or restarts from zero was not verified against the product specification's reset-behaviour table.
- Real brown-out behaviour of this cell + PCM + LDO at 3.3–3.5 V under a radio burst must be measured (scope on 3V3 at boot with a deliberately low cell, or PPK2 source mode stepping the voltage down).

---

## 6. Rough energy budgets and battery life with a 1500 mAh cell

### Takeaway
Nordic's published per-event numbers put a Thread sleepy end device at roughly 14–21 µC per data poll plus 2–3 µA sleep, and a BLE link at a 1 s interval in the 5–10 µA class; a 30 ms BLE connection is in the 100 µA class. Below about 50 µA of average firmware current the cell's own self-discharge (2–5 %/month ≈ 40–100 µA equivalent on 1500 mAh) dominates, so realistic standby life is about one to two years regardless of further firmware tuning.

### Cited Findings
- [V] Nordic OpenThread power figures (NCS "latest" = 3.4.99 docs, PPK2, 3.0 V, 0 dBm, polling period 1000 ms, at least 60 s, Thread CLI low-power sample). SED: nRF5340 DK 1270 µC/min, 17.8 µC per data poll, 3.31 µA sleep; nRF54L15 DK 980 µC/min, 14.3 µC per poll, 1.98 µA sleep. SSED (CSL 1000 ms): nRF5340 1130 µC/min, nRF54L15 857 µC/min. **The current page has no nRF52840 column.** — [NCS docs, OpenThread power consumption](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/protocols/thread/overview/power_consumption.html)
- [V, weaker] A search-result summary of an NCS version of the same page reported for the nRF52840 DK (v3.0.2), 0 dBm, 1000 ms polling: 3.19 µA sleep, 21.0 µC average data poll charge, 14.2 µC average CSL receive charge. This could not be re-confirmed by fetching the page (older-version URLs redirect). — [NCS 2.3.0 page (as indexed)](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.3.0/nrf/protocols/thread/overview/power_consumption.html)
- [V] SED attach cost: a DevZone thread reports ~3.4 s of high current per MLE attach attempt, tied to the poll period. — [DevZone 113874](https://devzone.nordicsemi.com/f/nordic-q-a/113874/high-power-usage-with-an-openthread-sed-during-the-mle-phase)
- [V] Nordic Academy (nRF54L15 DK, 0 dBm): default 30 ms peripheral connection interval draws around 80 µA; at 1000 ms interval the Online Power Profiler estimates 5.3 µA average with a crystal LF clock and 7.6 µA with the internal RC (measured 8.3 µA with RC); measured idle between events 2.55 µA. — [Nordic Academy, Designing low-power Bluetooth LE products](https://academy.nordicsemi.com/?p=46658)
- [V] nRF52840 advertising at 1000 ms, 0 dBm, 3 V, DCDC, LFXO: Online Power Profiler estimate quoted by a user as about 11 µA average (2 µA idle, 7 mA peak, 3.5 ms pulse); his own measurement was about 20 µA average with 7 µA idle, on a DK fed through an nPM1300 kit with peripherals, so the excess is his board, not the radio (Oct 2023). — [DevZone 104405](https://devzone.nordicsemi.com/f/nordic-q-a/104405/optimizing-advertising-power-nrf52840/448945)
- [V] Online Power Profiler caveats: it is a model, typically within about 5 % for the reference design, covers only the BLE stack, and reports a long-run average. — [Nordic OPP page](https://devzone.nordicsemi.com/nordic/power/w/opp/2/online-power-profiler-for-ble), [DevZone 114446](https://devzone.nordicsemi.com/f/nordic-q-a/114446/online-power-profiler-data-interpretation/500970)
- [V] Zigbee sleepy device on an actual XIAO nRF52840: 15–25 µA average (40 µA at full TX power), PPK2, Jan 2025. — [tomasmcguinness.com](https://tomasmcguinness.com/2025/01/02/more-adventures-in-nrf52840-power-consumption/)
- [V] Arduino/Bluefruit on a XIAO, BLE connected at 1 s interval, after fixes: about 50 µA idle between events, about 0.5 mA average over a duty cycle with sensor work (Jan 2026). — [Seeed forum 294652](https://forum.seeedstudio.com/t/realistic-expectations-of-sleep-currents-on-xiao-nrf52840-help/294652)

### Inferences
All rows are estimates built from the cited per-event numbers; the nRF52840 radio draws more than the nRF54L15, so nRF54 figures are scaled up by roughly 1.5–2×. Run the Online Power Profiler for nRF52840 and then measure.

| Mode (nRF52840, 0 dBm, DCDC, 3 V) | Estimated average, chip only | Basis |
|---|---|---|
| System OFF | 0.4–2 µA | PS table |
| System ON idle, RTC | 2.4–3.2 µA | PS table |
| BLE advertising, 1 s | ~11 µA | OPP figure quoted in DevZone 104405 |
| BLE advertising, 2 s | ~6–7 µA | half the event charge of the 1 s case + ~2.5 µA idle |
| BLE connected, 1 s interval, 1 notification/s | ~8–12 µA | nRF54L15 5.3 µA scaled, plus payload |
| BLE connected, 100 ms | ~45–60 µA | ~4–5 µC per event × 10/s + idle |
| BLE connected, 30 ms | ~130–170 µA | nRF54L15 80 µA scaled |
| Thread SED, poll 5 s | ~7–8 µA | 21 µC / 5 s + 3.2 µA |
| Thread SED, poll 30 s | ~4 µA | 21 µC / 30 s + 3.2 µA |

- [I] Add the board overhead at the BAT pads to each row: LDO ≈ 2.5 µA + divider ≈ 2.5 µA + flash DPD/leakage ≈ 1 µA ≈ **+6 µA**. Matter over Thread adds subscription reports, MLE keep-alives and occasional re-attach on top of bare polling; expect roughly 10–25 µA in practice (the XIAO Zigbee measurement of 15–25 µA is the nearest real data point).
- [I] The central chooses the BLE connection interval. Apple devices generally run sensor links at 15–30 ms unless the peripheral requests otherwise and the request is accepted, so the 30 ms row (plus peripheral latency, if granted) is the realistic riding-time figure; see `ble_cycling_apple_watch.md`.
- [I] Riding energy is small: 1 h/day connected at ~150 µA is 0.15 mAh/day ≈ 4.5 mAh/month ≈ 6 µA averaged over the month.
- [I] Battery-life arithmetic for 1500 mAh, assuming ~80 % usable (1200 mAh) down to a 3.3–3.4 V cutoff, self-discharge 2–5 %/month (= 30–75 mAh/month = 42–104 µA equivalent; range taken from the research brief, not from a fetched source) and ~3 µA PCM quiescent:

| Firmware + board average | Total equivalent drain | Life |
|---|---|---|
| 10 µA | 55–117 µA | 14–30 months |
| 25 µA | 70–132 µA | 12–24 months |
| 50 µA | 95–157 µA | 10–17 months |
| 100 µA | 145–207 µA | 8–11 months |
| 300 µA (flash or UART left awake) | 345–407 µA | 4–5 months |

- [I] Consequence for the plan: the target should be "no mistakes" (flash in DPD, no UART/USB, sense-based GPIO, no always-on LED), which lands at 10–30 µA. Chasing the difference between 8 µA System ON idle and 3 µA System OFF buys little against 40–100 µA of self-discharge; System OFF is worth using mainly as the low-battery protection state.

### Gaps
- Online Power Profiler numbers for nRF52840 at 30 ms, 100 ms and 1 s connection intervals and 2 s advertising were not obtained (the tool is interactive); the table is scaled from nRF54L15 data and one quoted nRF52840 advertising figure.
- No current nRF52840 SED row in the NCS 3.x docs; the 21.0 µC / 3.19 µA values come from an older doc version seen only through a search summary.
- Self-discharge rate and PCM quiescent current for this specific cell are assumed, not sourced.
- Must be measured: average current as a Matter-over-Thread SED on the XIAO with the real poll period, and while connected to the Apple Watch with the interval it actually grants.

---

## 7. Measuring microamps without a PPK2, and the "voltage over two weeks" method

### Takeaway
A PPK2 costs about €77–100 excluding VAT in the EU and is what every credible XIAO measurement in the sources used; it is the cheapest tool that captures both µA sleep and mA radio bursts. A DMM across a shunt works only for static states (System OFF, idle with no radio). Inferring µA-level consumption from battery voltage over two weeks is not reliable on a 1500 mAh LiPo.

### Cited Findings
- [V] PPK2 (NRF-PPK2) EU prices seen in late 2026: DigiKey Finland €76.87 excluding VAT (about €96.47 with VAT), in stock; RS Ireland €99.89 excluding VAT (€122.86 with VAT); RS Belgium €95.78 excluding VAT. Launch price was $89 (2020). — [DigiKey FI](https://www.digikey.fi/en/products/detail/nordic-semiconductor-asa/NRF-PPK2/13557476), [RS Ireland](https://ie.rs-online.com/web/p/communication-wireless-development-tools/2119949), [RS Belgium](https://befr.rs-online.com/web/p/development-kits/2119949/), [Nordic launch note](https://www.nordicsemi.com/Nordic-news/2020/12/Power-Profiler-Kit-II?lang=en)
- [V] Practice from the community: measure at the battery rail, not USB ("Measure the VBAT rail, not USB, ideally with a PPK2"); disconnect the debugger before measuring; a PPK2 in source mode can stand in for the battery at 3.6–4.4 V on the BAT pads. — [Seeed forum 294652](https://forum.seeedstudio.com/t/realistic-expectations-of-sleep-currents-on-xiao-nrf52840-help/294652), [Seeed forum 270491](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491), [Seeed forum 273177](https://forum.seeedstudio.com/t/xiao-nrf52840-battery-voltage-reading-circuit-increases-sleep-current/273177)
- [V] A plain multimeter in series at the BAT pads did resolve 2.5 µA vs 338 µA in System OFF for one user (Feb 2026). — [Seeed forum 271841](https://forum.seeedstudio.com/t/sleep-current-of-xiao-nrf52840-deep-sleep-vs-light-sleep/271841)
- [V] Why voltage is a poor gauge: a Zephyr sample comment records a cell falling "about linearly" from 3.95 V to 3.58 V over 15/16 of its life; OCV tables need a rested cell (30 min or more) and are quoted at 25 °C. — [Zephyr battery sample main.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/samples/boards/nordic/battery/src/main.c), [applied-ee fuel gauging notes](https://applied-ee.github.io/embedded/docs/power-battery/li-ion-integration/fuel-gauging-and-soc/)
- [V] Online Power Profiler output is a long-run average of the BLE stack only, so it cannot replace a measurement of the whole board. — [DevZone 114446](https://devzone.nordicsemi.com/f/nordic-q-a/114446/online-power-profiler-data-interpretation/500970)

### Inferences
- [I] DMM + shunt recipe: put a 1 kΩ 1 % resistor in series with the battery lead and read millivolts (1 mV = 1 µA; a 0.1 mV-resolution DMM resolves 0.1 µA). Fit a switch or jumper across the resistor and keep it closed during boot and any radio activity: 10 mA through 1 kΩ would drop 10 V, i.e. the board browns out. A Schottky diode in parallel is not enough on its own at these voltages. Valid only for System OFF and radio-off idle. A DMM's own µA range usually has a burden of 100 Ω–1 kΩ and the same brown-out problem.
- [I] For averaged current with the radio running without a PPK2: a 10 Ω shunt (10 µV per µA) plus a large capacitor is too insensitive for a DMM; a low-burden amplifier (uCurrent-class) feeding a scope or a DMM in slow averaging mode works, but costs about as much as a PPK2. A Joulescope-class instrument is far more capable and roughly ten times the price. Prices for these were not checked in this session.
- [I] Coulomb-style check that does work cheaply: run the firmware from a large low-leakage capacitor or supercap charged to 4.0 V and time the voltage drop (I = C × ΔV / Δt); with 1 F and 20 µA the rail falls about 72 mV per hour. Capacitor leakage must be measured first with no load.
- [I] Two-week voltage estimate: at 20–100 µA the firmware consumes 7–34 mAh in 14 days, 0.5–2.2 % of the cell, while self-discharge removes a comparable or larger amount (14–35 mAh). On the mid-curve slope (about 0.4 V over ~94 % of capacity, ≈ 4 mV per percent) the expected drop is 2–10 mV, the same size as ADC noise, reference drift and a few °C of room-temperature change. It can detect a gross fault (300 µA+ gives ~7 % = ~30 mV in two weeks) but cannot distinguish 10 µA from 50 µA. Use it as a regression alarm only.
- [I] Recommended minimum kit for this project: buy the PPK2 (also needed to verify Thread SED and BLE-connected averages in section 6), use source mode on the BAT pads at 3.7 V, and keep the DMM-shunt trick as a sanity check for System OFF.

### Gaps
- Current EU prices for uCurrent Gold and Joulescope were searched but not returned.
- No source was found that quantifies the error of voltage-based consumption estimates at µA level; the reasoning above is arithmetic on cited curve data.

---

## Must be measured on the real board (consolidated)

1. BAT-pad current with PPK2 (source mode 3.7 V): System OFF; System ON idle; advertising 1 s and 2 s; connected to the Watch at the granted interval; Matter/Thread SED at the chosen poll period. Each with flash DPD confirmed and P0.14 low.
2. That the P25Q16H is really in DPD (current delta of ~10 µA or JEDEC ID no longer readable), and that the sleep pinctrl state does not cause the "6 mA" case.
3. Console sensor line: open-circuit voltage, pull-up value, behaviour when the console sleeps or has no batteries, and that the tap does not disturb the console's cadence reading.
4. Reed bounce and closed-dwell time at low and high cadence; GPIO ISR latency jitter with the radio active.
5. Wake from System OFF with the magnet parked on the reed (no immediate-wake loop) and with the reed open.
6. ADC calibration against a DMM at two battery voltages; P0.17 charge-status levels; P0.13 charge current (50 vs 100 mA) and whether a full charge of the 1500 mAh cell completes.
7. Brown-out behaviour with a nearly empty cell (boot at 3.2–3.5 V) and the low-battery shutdown path; PCM cut-off voltage of this cell.
8. Watchdog reset and hard-fault reboot paths, with reset cause logged after reboot.
