# Toolchain and board: nRF Connect SDK + Matter-over-Thread on Seeed XIAO nRF52840 (`xiao_ble`), state on 29 Nov 2026

Legend: **[V]** = verified from the linked source during this research (Nov 2026). **[I]** = inference. Sources older than 2024 are flagged "(old)".

## 1. Flash layout with the factory Adafruit UF2 bootloader

### Takeaway
Zephyr's `xiao_ble` links the app at **0x27000** (after a reserved 156 kB SoftDevice S140 v7 region), keeps 32 kB storage at 0xEC000 and treats **0xF4000–0xFFFFF** as the UF2 bootloader; that leaves **788 kB app + 32 kB storage = 820 kB** between 0x27000 and 0xF4000. Zephyr never uses the SoftDevice region; it is dead space unless the bootloader/MBR arrangement is changed with a probe.

### Cited Findings
- [V] `xiao_ble_common.dtsi` includes `<nordic/nrf52840_partition_uf2_sdv7.dtsi>` (identical in upstream main and in sdk-zephyr `ncs-v3.4.2`). — [zephyr xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [sdk-zephyr ncs-v3.4.2](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] That dtsi defines: `0x00000000 SoftDevice s140 v7 (156 kB, read-only)`, `0x00027000 Application (788 kB, size 0xC5000)`, `0x000EC000 Storage (32 kB)`, `0x000F4000 UF2 boot partition (48 kB, read-only)`; `zephyr,code-partition = &code_partition`. — [nrf52840_partition_uf2_sdv7.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/dts/vendor/nordic/nrf52840_partition_uf2_sdv7.dtsi)
- [V] `xiao_ble_defconfig` sets `CONFIG_BUILD_OUTPUT_UF2=y` and `CONFIG_USE_DT_CODE_PARTITION=y` ("Build UF2 by default, supported by the Adafruit nRF52 Bootloader"). — [xiao_ble_defconfig](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_defconfig)
- [V] `CONFIG_USE_DT_CODE_PARTITION`: "the application will be linked into the flash partition selected by the zephyr,code-partition property". — [Kconfig.zephyr (ncs-v3.4.2)](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/Kconfig.zephyr)
- [V] Adafruit bootloader linker script for nRF52840: bootloader code `ORIGIN = 0xF4000` (38 kB), bootloader config 2 kB below 0xFE000, MBR params page at 0xFE000, bootloader settings at 0xFF000; UICR 0x10001014 holds the bootloader start address. — [Adafruit_nRF52_Bootloader linker/nrf52840.ld](https://github.com/adafruit/Adafruit_nRF52_Bootloader/blob/master/linker/nrf52840.ld)
- [V] Seeed's factory image is `Seeed_XIAO_nRF52840_bootloader-0.6.1_s140_7.3.0.hex` (bootloader 0.6.1 + SoftDevice S140 7.3.0); a `..._nosd.uf2` updater also exists in Seeed's core repo. — [0hotpotman0/BLE_52840_Core bootloader dir](https://github.com/0hotpotman0/BLE_52840_Core/tree/main/bootloader/Seeed_XIAO_nRF52840), [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] There is no `sense`-less special offset: plain `xiao_ble` and `xiao_ble/nrf52840/sense` share the same common dtsi, so both start at 0x27000 (not 0x1000). — [xiao_ble.dts](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble.dts)
- [V] With NCS sysbuild + Partition Manager and no `pm_static`, the app was placed at 0x0 with the full 1 MB ("Sysbuild defaults to full-chip partitioning unless overridden"); without sysbuild it landed at 0x27000 with 788 kB (Seeed forum, Apr 2025, NCS 3.0.x). — [Seeed forum thread p.3](https://forum.seeedstudio.com/t/cant-program-xiao-nrf52840-sense-using-nrf-connect-sdk-in-vscode/284577?page=3)
- [V] Community `pm_static.yml` that worked on NCS v3.0.2 with sysbuild, no MCUboot, `west flash -r uf2`: `sd_partition 0x0–0x27000`, `app 0x27000–0xEC000 (0xC5000)`, `storage 0xEC000–0xF4000 (0x8000)`, `adafruit_boot 0xF4000–0x100000 (0xC000)`, all `region: flash_primary`. — [Seeed forum thread p.3](https://forum.seeedstudio.com/t/cant-program-xiao-nrf52840-sense-using-nrf-connect-sdk-in-vscode/284577?page=3)

### Inferences
- [I] Usable space for app + Matter data is 0x27000–0xF4000 = 0xCD000 = **820 kB**. After Matter's 4 kB factory data and 32 kB settings, **784 kB** remain for code.
- [I] Zephyr/NCS do not call the SoftDevice (NCS links its own SoftDevice Controller library into the app; Thread uses the 802.15.4 driver), so the S140 blob at 0x1000–0x26FFF is unused. The partition is declared `read-only`, so Zephyr will not write it either.
- [I] Reclaiming it: the MBR page (0x0–0xFFF) must stay because it forwards reset to the bootloader. Reclaiming 0x1000–0x26FFF (152 kB) would need a bootloader build/flow that accepts a SoftDevice-less app at 0x1000 plus a custom DTS partition; not verified for the Seeed 0.6.1 bootloader. The clean alternative is to drop the UF2 bootloader entirely (needs an SWD probe) and use the stock `nrf52840dk`-style layout.

### Gaps
- Whether the Seeed 0.6.1 bootloader boots a UF2 app linked at 0x1000 (no-SoftDevice mode) was not verified from a source.
- Whether the Adafruit bootloader's UF2 writer refuses blocks addressed into 0xF4000+ (self-protection) was not verified.

## 2. Does a minimal Matter-over-Thread app fit, and how to partition

### Takeaway
Yes on paper: Nordic's own nRF52840 release builds are 554 kB (template) to 627 kB (light bulb) against 784 kB available; debug builds (693–777 kB) are marginal to impossible once USB CDC is added. In NCS v3.4.x Matter samples already use **DTS partitions, not Partition Manager** (`SB_CONFIG_PARTITION_MANAGER=n`), so write a devicetree overlay, not `pm_static.yml`. The stock nRF52840 Matter partition file puts factory data at 0xF7000 and settings at 0xF8000, **inside the XIAO's bootloader** — it must not be reused unchanged.

### Cited Findings
- [V] Matter add-on v1.0.0 doc, nRF52840 DK footprints in kB (application used/free out of a 960 kB slot; RAM used/free of 256): Template debug 693/267, release 554/406, RAM 157 and 154; Light Bulb debug 777, release 627, RAM 172/169; Light Switch 743/591; Contact Sensor 726/580; Temperature Sensor 726/580; Thermostat 752/589; Window Covering 727/578; Closure 765/620. MCUboot 23 kB, factory data 4 kB, settings 32 kB. "The release configurations are built with Link-Time Optimization (LTO)." — [Matter hardware and memory requirements (ncs-matter)](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/getting_started/hw_requirements.html)
- [V] Same page: nRF52840 is a supported Matter-over-Thread SoC; external flash (>= 1 MB) is required only for DFU on nRF52840. — [same](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/getting_started/hw_requirements.html)
- [V] NCS v3.4.2 `samples/matter/template/sysbuild.conf`: `SB_CONFIG_MATTER=y`, `SB_CONFIG_PARTITION_MANAGER=n`. — [sysbuild.conf](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/sysbuild.conf)
- [V] NCS v3.4.2 `dts/samples/matter/nrf52840_partitions.dtsi`: `/delete-node/` of boot/slot0/slot1/storage, then `mcuboot @0x0 28 kB`, `image-0 @0x7000 960 kB`, `factory-data @0xF7000 4 kB` (label `factory_data_partition`), `storage @0xF8000 32 kB`, `image-1` on external `mx25r64`. The nrf52840dk overlay includes it and sets `nordic,pm-ext-flash = &mx25r64`. — [nrf52840_partitions.dtsi](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/dts/samples/matter/nrf52840_partitions.dtsi), [nrf52840dk overlay](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/boards/nrf52840dk_nrf52840.overlay)
- [V] Template `Kconfig.sysbuild` defaults: `BOOTLOADER_MCUBOOT` on (except nRF21540 DK), `MATTER_FACTORY_DATA_GENERATE` on, DFU multi-image package on when MCUboot is on; `MATTER_OTA` is a sysbuild option that can default to `n` (done for nRF54LC10 DK). — [Kconfig.sysbuild](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/Kconfig.sysbuild)
- [V] Template `prj_release.conf` disables RTT, shell, OpenThread shell, CHIP shell, console, UART console, serial, log, printk, boot banner, NFC onboarding; enables `CONFIG_CHIP_FACTORY_DATA=y`, `CONFIG_CHIP_FACTORY_DATA_BUILD=y`, watchdog, `CONFIG_LTO=y`, and `CONFIG_DK_LIBRARY=y`. — [prj_release.conf](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/prj_release.conf)
- [V] Partition Manager: deprecated in v3.3, replaced by DTS partitioning; removed on main (v3.5.0 previews): "Removed Partition Manager ... All boards and applications must now use DTS partitioning." A `scripts/pm_to_dts.py` helper exists. Deprecated features are not removed from the v3.4 LTS branch. — [migration_partitions (v3.4.2)](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/doc/nrf/releases_and_maturity/migration/migration_partitions.rst), [changelog on main](https://github.com/nrfconnect/sdk-nrf/blob/main/doc/nrf/releases_and_maturity/releases/release-notes-changelog.rst), [v3.4.0 release notes](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/doc/nrf/releases_and_maturity/releases/release-notes-3.4.0.rst)
- [V] The Matter template sample's `platform_allow` lists only Nordic DKs (nrf52840dk, nrf5340dk, nrf54l15dk, ...), not `xiao_ble`. — [sample.yaml](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/sample.yaml)
- [V] (old, ~2023, NCS 2.3.0) Nordic support on DevZone: Matter lighting example "requires more buttons than Seeed XIAO BLE which only has a Reset button"; only Nordic DKs are supported by the examples. That attempt (MCUboot + external-flash secondary slot over SPI) hit link errors and no working result is shown. — [DevZone 97985](https://devzone.nordicsemi.com/f/nordic-q-a/97985/matter-with-seed-xiao-nrf52840)

### Inferences
- [I] Proposed XIAO layout (DTS overlay; delete the four board partitions and redefine): `sd/reserved 0x0–0x27000 (read-only)`, `code_partition @0x27000 size 0xC4000 (784 kB)`, `factory_data_partition @0xEB000 4 kB`, `storage_partition @0xEC000 32 kB` (unchanged), `boot_partition @0xF4000 48 kB (read-only)`. Keep `zephyr,code-partition = &code_partition` and the label names the Matter code expects (`factory_data_partition`, `storage_partition`).
- [I] Sysbuild side: no MCUboot (`SB_CONFIG_BOOTLOADER_NONE=y` or equivalent), `SB_CONFIG_MATTER_OTA=n`, `SB_CONFIG_DFU_MULTI_IMAGE_PACKAGE_BUILD=n`, keep `SB_CONFIG_PARTITION_MANAGER=n`. App side: `CONFIG_CHIP_DFU_OVER_BT_SMP=n`, `CONFIG_DK_LIBRARY=n` (no DK buttons/LEDs), factory data either kept (4 kB) or disabled with `CONFIG_CHIP_FACTORY_DATA=n` for a dev build with test credentials.
- [I] Headroom: Nordic's numbers include MCUboot-related app code (DFU, OTA requestor); a no-OTA build should be smaller than 554–627 kB. Release light bulb 627 kB leaves ~157 kB; adding USB CDC logging will cost some tens of kB (not measured). Debug light bulb (777 kB) leaves ~7 kB — treat debug builds with full logging/shell as not fitting.
- [I] The factory-data hex/merge step and `west flash -r uf2`: only `zephyr.uf2` of the app image is written through UF2, so a separately generated `factory_data.hex` must be merged into the UF2 (addresses 0xEB000) or written by the app/probe.

### Gaps
- No published footprint for an nRF52840 Matter build without MCUboot/OTA; real size must be measured with a first build.
- No source confirms the exact sysbuild Kconfig names for "no bootloader" in v3.4.2 Matter samples (the nRF21540 DK variant builds without MCUboot, so the path exists).

## 3. Is an SWD probe required; logging over USB

### Takeaway
A probe is not strictly required (UF2 flashing + USB CDC console work), but every source on unbricking, bootloader restore and debugging assumes one; treat a cheap SWD probe as required insurance for Matter work. USB CDC is the board's default console, and Nordic's own Matter overlays disable USB to save power.

### Cited Findings
- [V] Zephyr board doc: the UF2 bootloader "does not support debugging the device"; for debugging use an external probe via the "Seeeduino XIAO Expansion Board or solder an SWD header onto the back side of the board". Runners configured: nrfutil, nrfjprog, jlink, pyocd, openocd, uf2, blackmagicprobe. — [Zephyr xiao_ble doc](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html), [board.cmake](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/board.cmake)
- [V] The board includes `boards/common/usb/cdc_acm_serial.dtsi` and its Kconfig defaults, i.e. console/shell over USB CDC ACM is the default; doc recommends `CONFIG_BOOT_DELAY=5000` so early prints are not lost before USB enumerates. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [Zephyr xiao_ble doc](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html)
- [V] Nordic's nRF52840 DK Matter overlay sets `&usbd { status = "disabled"; }` under "Disable unused peripherals to reduce power consumption". — [nrf52840dk overlay](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/samples/matter/template/boards/nrf52840dk_nrf52840.overlay)
- [V] Community reports (forum, 2023–2025, anecdotal): USB CDC kept a XIAO from sleeping (~140 uA best case with it on); an un-suspended P25Q16H costs ~1 mA in System ON idle; with flash in deep power-down and USB off, XIAO idles at ~2.5–12 uA and ~1 uA in System OFF. — [Seeed forum low power](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491), [DevZone 97377 (old, 2023)](https://devzone.nordicsemi.com/f/nordic-q-a/97377/xiao-ble-drawing-570ua-with-zephyr/415003), [qarnet/Zephyr-XIAO-nRF52840-Ultra-Low-Power](https://github.com/qarnet/Zephyr-XIAO-nRF52840-Ultra-Low-Power)
- [V] Raspberry Pi Debug Probe: CMSIS-DAP, 3V3 SWD, launched at USD 12; works with OpenOCD. — [raspberrypi.com](https://www.raspberrypi.com/products/debug-probe/)
- [V] NCS install doc requires SEGGER J-Link software v9.82 for Nordic's tooling. — [Installing the nRF Connect SDK](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/installation/install_ncs.html)
- [V] A DevZone user programmed a XIAO nRF52840 from an nRF52840 DK used as the SWD programmer. — [DevZone 127241](https://devzone.nordicsemi.com/f/nordic-q-a/127241/xiao-nrf52840---can-flash-but-code-will-not-run-flash-location)

### Inferences
- [I] Practical recommendation: develop with UF2 + USB CDC logs in a "dev" config; build the battery "release" config with USB, console and logging off. Keep one CMSIS-DAP probe (RPi Debug Probe or a Pico with debugprobe firmware, via `west flash -r pyocd`/`openocd`) or an nRF52840 DK for recovery and for RTT when USB is off. Nordic's `nrfutil device`/`west flash` default path expects J-Link; CMSIS-DAP needs the pyocd/openocd runner.
- [I] RTT needs a probe, so without one the only log channel is USB CDC (or UART on D6/D7 = P1.11/P1.12 with a USB-UART adapter).
- [I] Early crashes before USB enumeration are invisible over CDC; this is the main debugging cost of going probe-less.

### Gaps
- EU/Poland street prices for J-Link EDU Mini, nRF52840 DK, RPi Debug Probe and the Seeed expansion board were not found in this pass (only the USD 12 launch price of the RPi probe).
- No measured USB-on vs USB-off current for a Thread sleepy end device on XIAO was found.

## 4. Recovery

### Takeaway
Double-tap reset enters the UF2 bootloader regardless of what the app does, because the bootloader runs first; an app cannot lock you out unless flash at 0xF4000+ (or the MBR/UICR) is overwritten. The realistic ways to destroy the bootloader are an SWD "erase all" and a partition layout that puts settings/factory data above 0xF4000. Restoring needs SWD and Seeed's 0.6.1 hex.

### Cited Findings
- [V] Enter bootloader: connect USB and double-tap reset; a mass-storage drive appears; copy `zephyr/zephyr.uf2`; board resets into the app. — [Zephyr xiao_ble doc](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html), [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] Double-reset detection is a bootloader feature using a no-init RAM word (`DBL_RESET` at 0x20007F7C) — independent of the application. — [Adafruit linker script](https://github.com/adafruit/Adafruit_nRF52_Bootloader/blob/master/linker/nrf52840.ld)
- [V] "Erase all" from the nRF Connect VS Code extension removes the bootloader and SoftDevice; after reloading them, flashing without Erase All works. — [DevZone 127241](https://devzone.nordicsemi.com/f/nordic-q-a/127241/xiao-nrf52840---can-flash-but-code-will-not-run-flash-location)
- [V] Restore procedure (Seeed): J-Link on the SWD pads, J-Flash, target nRF52840, program `Seeed_XIAO_nRF52840_Sense_bootloader-0.6.1_s140_7.3.0.hex` (non-Sense file: `Seeed_XIAO_nRF52840_bootloader-0.6.1_s140_7.3.0.hex`). — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/), [bootloader files](https://github.com/0hotpotman0/BLE_52840_Core/tree/main/bootloader/Seeed_XIAO_nRF52840)
- [V] One user's board stopped responding to single-tap reset after an SWD write and a restored memory dump did not fix it (Apr 2025). — [Seeed forum thread p.3](https://forum.seeedstudio.com/t/cant-program-xiao-nrf52840-sense-using-nrf-connect-sdk-in-vscode/284577?page=3)
- [V] UF2 runner mismatch: Zephyr's `board.cmake` passes `--board-id=Seeed_XIAO_nRF52840_Sense`, while upstream Adafruit defines `UF2_BOARD_ID "nRF52840-SeeedXiao-v1"` and volume label `XIAO-BOOT`; users report "No matching UF2 partitions found" from `west flash -r uf2`. — [board.cmake](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/board.cmake), [Adafruit board.h](https://github.com/adafruit/Adafruit_nRF52_Bootloader/blob/master/src/boards/xiao_nrf52840_ble/board.h), [Seeed forum thread](https://forum.seeedstudio.com/t/cant-program-xiao-nrf52840-sense-using-nrf-connect-sdk-in-vscode/284577?page=2)
- [V] The board DTS sets `&uicr { gpio-as-nreset; }`; the only button is reset. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)

### Inferences
- [I] If the app crashes early or never enables USB, double-tap reset still works (bootloader owns reset). The danger is runtime flash writes: Matter settings (NVS/ZMS) or factory data placed at 0xF7000/0xF8000 (the stock nRF52840 Matter layout) would erase bootloader pages on first boot. Mark the bootloader partition `read-only` and assert the storage addresses at build time.
- [I] If `west flash -r uf2` fails on the board-id check, copy `build/<app>/zephyr/zephyr.uf2` to the mounted volume by hand (`cp`), which bypasses the runner's INFO_UF2.TXT match.
- [I] With sysbuild, flash the app image's `zephyr.uf2`, not `merged.hex` converted to UF2 (a forum user's converted merged.hex did not run).

### Gaps
- No source states whether the Seeed bootloader write-protects itself (BPROT/ACL) against a running application.

## 5. Which NCS version; nRF52840 status

### Takeaway
Use **nRF Connect SDK v3.4.x LTS (latest stable v3.4.2; v3.4.3-rc1 tagged)**. It is officially the **last release line with nRF52 Series support** (5-year LTS), and on `main`/v3.5.0 previews Nordic has already **removed Thread on nRF52**, removed Partition Manager, and moved all Matter samples to the `ncs-matter` add-on. nRF52840 Matter is therefore frozen on v3.4.x, not dropped.

### Cited Findings
- [V] v3.4.0 release notes: "This release has long-term support (LTS) for a period of five years"; "The nRF Connect SDK v3.4.0 and its patch releases are the last releases that include support for nRF52 Series devices. The nRF52 Series devices are considered feature complete, and support for them will be removed from samples and applications in the development branch." — [release-notes-3.4.0.rst](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/doc/nrf/releases_and_maturity/releases/release-notes-3.4.0.rst)
- [V] sdk-nrf tags on 29 Nov 2026: v3.5.0-preview1..5, v3.4.3-rc1, v3.4.2, v3.4.1, v3.4.0, v3.3.5, v3.2.6. Install page calls v3.4.2 "the latest stable SDK". — [sdk-nrf tags](https://github.com/nrfconnect/sdk-nrf/tags), [install doc](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/installation/install_ncs.html)
- [V] Changelog on main (v3.4.99): Thread — "Removed: Support for nRF52 Series devices from Thread in the nRF Connect SDK. OpenThread cannot be enabled on nRF52 SoCs. The prebuilt OpenThread libraries for the nRF52840 device from nrfxlib." Matter — "Moved all Matter samples, shared sample infrastructure, devicetree partition files, and Matter-specific snippets from sdk-nrf to the separate Matter add-on repository (ncs-matter)." — [release-notes-changelog.rst on main](https://github.com/nrfconnect/sdk-nrf/blob/main/doc/nrf/releases_and_maturity/releases/release-notes-changelog.rst)
- [V] sdk-nrf v3.4.2 still contains `samples/matter/*` (template, light_bulb, light_switch, lock, ...); on main the directory is gone. — [v3.4.2 samples/matter](https://github.com/nrfconnect/sdk-nrf/tree/v3.4.2/samples/matter)
- [V] Matter add-on: "Starting with Matter 1.6, support is provided through the Matter add-on"; version table maps Matter 1.6.0 (spec 17 Jun 2026) to NCS v3.4.0 / add-on v1.0.0; 1.5.0 → v3.2.0; 1.4.2 → v3.1.0; 1.4.1 → v3.0.0; 1.4.0 → v2.9.0. — [Matter development model](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/overview/dev_model.html)
- [V] `ncs-matter` tags: v1.0.0, v1.0.1 (pins sdk-nrf v3.4.0); its `main` west.yml pins `sdk-nrf v3.4.2` and still ships `nrf52840dk_nrf52840` overlays and `dts/nrf52840_partitions.dtsi`. — [ncs-matter west.yml](https://github.com/nrfconnect/ncs-matter/blob/main/west.yml), [ncs-matter repo](https://github.com/nrfconnect/ncs-matter)
- [V] CSA lists a certified Matter 1.5.0 component for "nRF Connect SDK with nRF52, nRF53 and nRF54L Series SoCs" (certified 18 Mar 2026). — [CSA product page](https://csa-iot.org/csa_product/nrf-connect-sdk-with-nrf52-nrf53-and-nrf54l-series-socs/)

### Inferences
- [I] Two workable bases: (a) plain sdk-nrf v3.4.2 with in-tree Matter samples; (b) `ncs-matter` v1.0.x on top of sdk-nrf v3.4.x for Matter 1.6. Either way pin to v3.4.x; never track `main`, where OpenThread no longer builds for nRF52.
- [I] When the add-on later rebases onto v3.5+, nRF52840 will most likely disappear from it too; pin the add-on revision as well.
- [I] No report was found that v3.4.x Matter samples fail to fit on nRF52840; Nordic's own table still shows 333–406 kB free in release builds on the DK.

### Gaps
- Which Matter spec version the in-tree v3.4.2 samples implement (1.5 vs 1.6) was not confirmed.
- The add-on's "Requirements and setup" page (exact `west init` line) was not read.

## 6. macOS (Apple Silicon) install, workspace layout, CI

### Takeaway
Install with `nrfutil sdk-manager` (or the nRF Connect for VS Code extension, which wraps it); on macOS the SDK and toolchain are forced into `/opt/nordic/ncs/`. Use a west "workspace application" (manifest in the app repo importing `sdk-nrf` at a pinned tag), modelled on `nrfconnect/ncs-example-application`, and build in CI with the `ghcr.io/nrfconnect/sdk-nrf-toolchain` image.

### Cited Findings
- [V] Commands: `nrfutil install sdk-manager`; `nrfutil sdk-manager search`; `nrfutil sdk-manager install <version>`; shell: `nrfutil sdk-manager toolchain launch --ncs-version <version> --shell`. The page documents no `toolchain-manager` command any more. — [Installing the nRF Connect SDK](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/installation/install_ncs.html)
- [V] macOS: supported only on ARM64; x64 not supported on macOS 26; SDK must live in `/opt/nordic/ncs/`, toolchains in `/opt/nordic/ncs/toolchains` ("other locations are not allowed"). — [same](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/installation/install_ncs.html)
- [V] Manual workspace: `west init -m https://github.com/nrfconnect/sdk-nrf --mr v3.4.2 <dir>`, `west update`, `west zephyr-export`. VS Code path: "Install SDK in VS Code" installs the extension plus latest stable SDK and toolchain. — [same](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/installation/install_ncs.html)
- [V] `nrfconnect/ncs-example-application` (pushed Oct 2026): west manifest in the app repo with `nrf` project `import: true`; ships CI workflows `build-using-docker.yml` and `build-using-toolchain-bundle.yml`. — [ncs-example-application](https://github.com/nrfconnect/ncs-example-application)
- [V] sdk-nrf's `docker.yml` workflow builds and pushes `ghcr.io/nrfconnect/sdk-nrf-toolchain:<toolchain id>`. — [docker.yml (v3.4.2)](https://github.com/nrfconnect/sdk-nrf/blob/v3.4.2/.github/workflows/docker.yml)
- [V] The Matter add-on is itself a west manifest repo: `self: path: ncs-matter`, importing `nrf` at v3.4.x and `sdk-connectedhomeip`. — [ncs-matter west.yml](https://github.com/nrfconnect/ncs-matter/blob/main/west.yml)

### Inferences
- [I] App-repo manifest for this project: one project `nrf` (`repo-path: sdk-nrf`, `revision: v3.4.2`, `import: true`); if Matter 1.6 is wanted, import `ncs-matter` at a pinned tag instead. Reproducibility = pinned tag + toolchain bundle id matching that tag.
- [I] Flashing from macOS without a probe is just `cp build/<app>/zephyr/zephyr.uf2 /Volumes/<XIAO volume>/`.

### Gaps
- Disk footprint and clean-build times on Apple Silicon were not found in a source (a full NCS workspace plus toolchain is typically several GB; a Matter build compiles the whole connectedhomeip stack and takes minutes — unverified recall, measure locally).
- Whether the VS Code extension can open a workspace outside `/opt/nordic/ncs` for a T2 app on macOS was not confirmed.

## 7. XIAO devicetree and hardware facts

### Takeaway
Zephyr's board file covers LEDs, QSPI flash (with deep-power-down timings), DCDC, USB, UART/I2C/SPI and enables the 802.15.4 radio; it does **not** describe the battery divider, the charge-current pin or any user button — those need an application overlay.

### Cited Findings
- [V] LEDs, active low: red P0.26 (`led0`), green P0.30 (`led1`), blue P0.06 (`led2`); `pwm-led0` on P0.17 (inverted). — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [pinctrl](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble-pinctrl.dtsi)
- [V] No `gpio-keys`/button node exists; hardware list names only a "Reset button"; `gpio-as-nreset` is set. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [board doc](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html)
- [V] QSPI flash node `p25q16h` (`nordic,qspi-nor`, JEDEC 85 60 15, `size = <16777216>` bits = 2 MB, `has-dpd`, `t-enter-dpd = 3000`, `t-exit-dpd = 8000`); pins SCK P0.21, IO0 P0.20, IO1 P0.24, IO2 P0.22, IO3 P0.23, CSN P0.25 (CSN pulled up in sleep state). Status "okay" by default. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] Community: the P25Q16H is not put to sleep automatically and costs ~1 mA; fixes are sending DPD (0xB9) / suspending the device via device PM (`CONFIG_PM_DEVICE=y`), after which ~2.5 uA is reached. — [DevZone 114224](https://devzone.nordicsemi.com/f/nordic-q-a/114224/external-flash-to-sleep/500418), [Seeed forum](https://forum.seeedstudio.com/t/low-power-with-xiao-nrf52840-on-zephyr-rtos/270491)
- [V] DCDC: no `CONFIG_BOARD_ENABLE_DCDC` in the board any more (the board dir has no such Kconfig); it is devicetree: `&reg1 { regulator-initial-mode = <NRF5X_REG_MODE_DCDC>; }` and `&reg0 { status = "okay"; }`. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi), [board directory](https://github.com/nrfconnect/sdk-zephyr/tree/main/boards/seeed/xiao_ble)
- [V] Radio: `chosen { zephyr,ieee802154 = &ieee802154; }` and `&ieee802154 { status = "okay"; }` are in the board file. — [xiao_ble_common.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_common.dtsi)
- [V] 32 kHz source: the nRF clock driver defaults to `CLOCK_CONTROL_NRF_K32SRC_XTAL` and the board defconfig does not override it. — [Kconfig.nrf](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/drivers/clock_control/Kconfig.nrf), [xiao_ble_defconfig](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/xiao_ble_defconfig)
- [V] Battery sense (Seeed): P0.31 (AIN7) reads battery voltage; P0.14 (READ_BAT_ENABLE) must be driven LOW to read; leaving it HIGH can put more than 3.6 V on P0.31. Charge current: P0.13 high-impedance = ~50 mA, P0.13 output LOW = ~100 mA. Charger listed as BQ25101 (one FAQ cites BQ25100). — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/), [board doc](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html)
- [V] Connector map: D0 P0.02, D1 P0.03, D2 P0.28, D3 P0.29, D4 P0.04 (SDA), D5 P0.05 (SCL), D6 P1.11 (UART TX), D7 P1.12 (UART RX), D8 P1.13 (SCK), D9 P1.14 (MISO), D10 P1.15 (MOSI). — [seeed_xiao_connector.dtsi](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/seeed/xiao_ble/seeed_xiao_connector.dtsi)
- [V] Seeed claims standby "less than 5 uA". — [Seeed wiki](https://wiki.seeedstudio.com/XIAO_BLE/)
- [V] A newer upstream board `xiao_nrf52840_plus` exists as a separate Zephyr board. — [Zephyr docs](https://docs.zephyrproject.org/latest/boards/seeed/xiao_nrf52840_plus/doc/index.html)

### Inferences
- [I] Since Zephyr defaults to LFXO and the board works upstream with that default, a 32.768 kHz crystal is fitted; an HFXO (32 MHz) is mandatory for any nRF52840 radio use and the board file enables 802.15.4, so it is fitted too. Neither was confirmed from the schematic.
- [I] The battery divider, P0.14 enable and P0.13 need an app overlay (`voltage-divider` on ADC channel 7 with `power-gpios` on P0.14 active low; P0.13 as a GPIO). Divider resistor values must be taken from the schematic.
- [I] If the QSPI flash is unused (no OTA), either suspend it once at boot via device PM or disable the node and send DPD manually; leaving the node enabled and idle is the ~1 mA trap.

### Gaps
- Divider resistor values, crystal part numbers and the SWD pad layout were not extracted (Seeed shows them only in images/schematic PDF).

## 8. Public projects of Matter/Thread on XIAO nRF52840

### Takeaway
No public, working NCS Matter-over-Thread project for the XIAO nRF52840 was found; the evidence is one unresolved 2023 DevZone attempt, general Zephyr/NCS-on-XIAO threads about the 0x27000 offset, and a Seeed Matter tutorial that targets the newer XIAO nRF54LM20A instead.

### Cited Findings
- [V] (old, ~2023) DevZone "matter with Seed XIAO nrf52840": NCS 2.3.0, built for `nrf52840dk_nrf52840` with a hand-edited overlay, MCUboot + P25Q16H secondary slot; link errors, no confirmed success; Nordic advised building for `xiao_ble` and noted the button shortage. — [DevZone 97985](https://devzone.nordicsemi.com/f/nordic-q-a/97985/matter-with-seed-xiao-nrf52840)
- [V] Seeed's own Matter wiki is for the XIAO nRF54LM20A (Thread border router + Matter device), not the nRF52840. — [Seeed wiki: xiao nrf54lm20a with matter](https://wiki.seeedstudio.com/xiao_nrf54lm20a_with_matter/)
- [V] Seeed's Zephyr wiki for XIAO nRF52840 points to community examples (Cosmic-Bee/xiao-zephyr-examples) and `west flash -r uf2`. — [Seeed wiki: XIAO nRF52840 Zephyr RTOS](https://wiki.seeedstudio.com/XIAO-nRF52840-Zephyr-RTOS)
- [V] Lessons from NCS-on-XIAO threads (2025–2026): sysbuild/PM ignores the board's 0x27000 partition unless a static layout is given; "Erase all" kills the bootloader; `CONFIG_USE_DT_CODE_PARTITION` and sysbuild interact (one user only got a 0x0 app after disabling sysbuild). — [Seeed forum](https://forum.seeedstudio.com/t/cant-program-xiao-nrf52840-sense-using-nrf-connect-sdk-in-vscode/284577?page=3), [DevZone 127241](https://devzone.nordicsemi.com/f/nordic-q-a/127241/xiao-nrf52840---can-flash-but-code-will-not-run-flash-location)

### Inferences
- [I] This project would be first-of-its-kind in public; budget time for board bring-up (partitions, no-DK-library UI, factory data in UF2) before any Matter feature work. A fallback that de-risks it is erasing the UF2 bootloader and using Nordic's stock nRF52840 layout via SWD.

### Gaps
- GitHub code search for private/less-indexed projects (OpenThread CLI/RCP on `xiao_ble`) was not exhaustive.
