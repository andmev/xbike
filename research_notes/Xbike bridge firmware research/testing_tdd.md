# Test-driven development and verification strategy for Zephyr / NCS firmware (nRF52840, BLE peripheral + Matter over Thread)

Research date: 29 Nov 2026. Marks: **[V]** = read in a source this session (URL given); **[I]** = inference or background knowledge not re-verified this session. "Linux-only" is called out wherever it applies. Sources older than 2023 are flagged **(pre-2023)**. Zephyr "latest" docs at the time of reading were 4.4.99; the project is pinned to NCS v3.4.2 (`sdk-zephyr` revision `ncs-v3.4.2`), so option names should be re-checked against the pinned tree.

## 1. Zephyr test tooling: ztest, Twister, native_sim, FFF, emulators, time, coverage

### Takeaway
Everything Zephyr offers for host testing (`native_sim`, the `unit_testing` board, BabbleSim) is built on the POSIX architecture, which the Zephyr docs say is "known to not work on macOS"; on the Mac these layers need a Linux container/VM, and they run natively only in Linux CI. Inside Linux the tooling is complete: ztest suites with fixtures and parameterised tests, FFF fakes, GPIO/ADC emulators with a software API to drive inputs, deterministic simulated time, ASan/UBSan and gcov/lcov coverage with branch data.

### Cited Findings
**Host OS limits**
- [V] POSIX arch: "This port is designed and tested to run in Linux." and "The POSIX architecture is known to **not** work on macOS". Windows needs a Linux VM/WSL2. — [Zephyr POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html)
- [V] ztest docs: unit tests (`unit_testing` board) run only on Linux; Windows and macOS users need containers or a Linux VM. — [Zephyr ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] Nordic staff on DevZone: "Running tests with Twister on the native_posix board is not supported on macOS" (thread shown as "over 1 year ago", NCS "v3.x"; the reply does not mention native_sim or Docker). — [DevZone 125522](https://devzone.nordicsemi.com/f/nordic-q-a/125522/issues-running-zephyr-unit-tests-with-twister-on-macos)
- [V] `native_sim` default is a 32-bit ILP32 build: "This target requires either a 64 bit system with multilib support installed or one with a 32bit userspace"; `native_sim/native/64` builds LP64 for hosts that cannot build/run 32-bit binaries. 32-bit needs the 32-bit C library (`gcc-multilib` on Debian/Ubuntu). — [native_sim](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html), [POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html)
- [V] A DevZone user reported Nordic's nrf-docker image failing on Apple Silicon for a native_sim hello-world build; another said Zephyr's own Docker image works (search-result summary, thread not read in full). — [DevZone 121651](https://devzone.nordicsemi.com/f/nordic-q-a/121651/nordicplayground-nrf-docker-instructions-code-fail-to-build-image-on-apple-silicon/538691)

**ztest (new API)**
- [V] Two modes: integration tests (full Zephyr image, usually `native_sim`) and unit tests on the `unit_testing` board, where "the Zephyr kernel and operating system are not built at all". — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] `ZTEST_SUITE(suite_name, predicate, setup, before, after, teardown)`; `ZTEST(suite, test)`; `ZTEST_F` gives a `fixture` of type `<suite>_fixture`; `ZTEST_P` with `ZTEST_DEFINE_PARAM_VALUES*` / `ZTEST_INSTANTIATE_TEST_SUITE_P` for value-parameterised (table-driven) tests; `zassert_*` stops the test, `zexpect_*` records and continues, `zassume_*` skips; `ZTEST_EXPECT_FAIL` / `ZTEST_EXPECT_SKIP`; `ZTEST_RULE(name, before, after)` runs around every test (e.g. to reset FFF fakes). — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] Unit-test CMake: `find_package(Zephyr COMPONENTS unittest REQUIRED HINTS $ENV{ZEPHYR_BASE})`, sources added to target `testbinary`, scenario marked `type: unit`, built with `-DBOARD=unit_testing`. — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] Native binary test selection: `zephyr.exe -list`, `zephyr.exe -test="suite::test"`. `CONFIG_ZTEST_SHUFFLE` (seed via twister `--seed`), `CONFIG_ZTEST_REPEAT`. Ztress (`ZTRESS_EXECUTE`, `ZTRESS_THREAD`, `ZTRESS_TIMER`) for concurrency stress. — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] FFF: include `<zephyr/fff.h>`, `DEFINE_FFF_GLOBALS`, `DEFINE_FAKE_VOID_FUN`, `RESET_FAKE`; Zephyr also ships FFF-based fake drivers selected from devicetree (`zephyr,fake-*`, e.g. `zephyr,fake-pwm`, `zephyr,fake-rtc`). — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)

**Twister**
- [V] Scenario file keys: `tags`, `skip`, `slow`, `build_only`, `filter`, `timeout` (default 60 s), `harness`, `harness_config`, `extra_configs`, `platform_allow`, `platform_exclude`, `integration_platforms`, `type` (`integration` default, `unit` for host unit tests). Harnesses: `ztest`, `test`, `console`, `pytest`, `gtest`, `robot`, `ctest`, `shell`, `power`, `display_capture`, `script`, `bsim`. — [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html)
- [V] Latest docs detect scenarios from `tests.yaml` and state "`sample.yaml` and `testcase.yaml` support is deprecated". NCS v3.4.2 itself still ships `tests/unity/example_test/testcase.yaml`, while `ncs-example-application` main uses `tests/lib/custom/tests.yaml`. — [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html), [sdk-nrf v3.4.2 tests/unity](https://github.com/nrfconnect/sdk-nrf/tree/v3.4.2/tests/unity), [ncs-example-application](https://github.com/nrfconnect/ncs-example-application/tree/main/tests/lib/custom)
- [V] Commands: `west twister -T tests/foo/bar/`, `west twister --scenario <name>`, `west twister --list-tests -T ...`; options `-p/--platform`, `-G/--integration`, `--build-only`, `-O/--outdir`, `--seed`, `--quarantine-list`. Outputs `twister.json`, `twister.xml`, `twister_report.xml` (JUnit), `twister.log`, `twister_footprint.json` (with `--footprint-report`). — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html), [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html)
- [V] On hardware: `--device-testing`, `--device-serial`, `--device-serial-pty` (not on Windows), `--hardware-map`, `--flash-command`, `--fixture`, `--west-flash`. — [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html)

**native_sim behaviour**
- [V] "No time passes while the CPU is running"; simulated time is decoupled from host time and aims at "several minutes of simulated time per wall time second"; runs are "fully reproducible". `--rt` / `--no-rt`, `--rt-ratio=<ratio>`, `-rt-drift=`, default from `CONFIG_NATIVE_SIM_SLOWDOWN_TO_REAL_TIME`; `native_rtc_adjust_clock()` changes the ratio at run time. — [POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html), [native_sim](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html)
- [V] Limits: "There can not be busy wait loops in the application code" (they stall forever; use kernel primitives, `k_cpu_idle()` or `k_busy_wait()`); interrupts do not arrive while code executes; no hard-coded memory addresses / no MMIO; cannot debug HW/SW races or timing. `CONFIG_USERSPACE`, `CONFIG_HW_STACK_PROTECTION`, `CONFIG_STACK_CANARIES` and `CONFIG_THREAD_ANALYZER` are unsupported because thread stacks are not real call stacks. — [POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html)
- [V] Peripherals listed for native_sim include interrupt controller, timer, entropy, RTC, UART (PTY/TTY), flash simulator, EEPROM simulator, fuel gauge, USB controller, Bluetooth controller (HCI user channel), and in devicetree the GPIO emulator, ADC emulator, emulated RTC. Sanitizers: `CONFIG_ASAN` (needs host libasan) and `CONFIG_UBSAN`; gdb and valgrind work. — [native_sim](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html)

**Emulators**
- [V] Emulator table: ADC `CONFIG_ADC_EMUL` / `zephyr,adc-emul`; GPIO `CONFIG_GPIO_EMUL` / `zephyr,gpio-emul`; flash simulator `CONFIG_FLASH_SIMULATOR` / `zephyr,sim-flash` (can persist to a host file on native_sim); RTC `CONFIG_RTC_EMUL`; I2C/SPI/UART bus emulators. "Can be built for any target with enough RAM and flash." — [Zephyr emulators](https://docs.zephyrproject.org/latest/hardware/emulator/index.html)
- [V] In the pinned tree: `gpio_emul_input_set(port, pin, value)`, `gpio_emul_input_set_dt(spec, value)`, `gpio_emul_input_set_masked`, `gpio_emul_output_get(_dt)`, `gpio_emul_flags_get(_dt)`. — [gpio_emul.h @ ncs-v3.4.2](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/include/zephyr/drivers/gpio/gpio_emul.h)
- [V] In the pinned tree: `adc_emul_const_value_set`, `adc_emul_const_raw_value_set`, `adc_emul_value_func_set` (callback type `adc_emul_value_func`), `adc_emul_raw_value_func_set`, `adc_emul_ref_voltage_set`; a fuel-gauge emulator header `emul_fuel_gauge.h` also exists. — [adc_emul.h @ ncs-v3.4.2](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/include/zephyr/drivers/adc/adc_emul.h), [emul_fuel_gauge.h](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/include/zephyr/drivers/emul_fuel_gauge.h)

**Coverage**
- [V] native_sim: `west build -b native_sim ... -- -DCONFIG_COVERAGE=y`, run `zephyr.exe`, then `lcov --capture --directory ./ --output-file lcov.info -q --rc lcov_branch_coverage=1` and `genhtml lcov.info --output-directory lcov_html -q --ignore-errors source --branch-coverage --highlight --legend` (lcov ≥ 1.14 or gcovr ≥ 4.2). — [Zephyr coverage](https://docs.zephyrproject.org/latest/develop/test/coverage.html)
- [V] Twister: `west twister --coverage -p native_sim -T tests/...`; `west twister --coverage -p unit_testing -T tests/unit`; out-of-tree code needs `--coverage-basedir`; `--coverage-tool lcov` (gcovr is default); `--gcov-tool`; `--coverage-per-test` (enables `CONFIG_ZTEST_COVERAGE_PER_TEST`, needs lcov). Output `twister-out/coverage/index.html` and `twister-out/coverage.json`. — [Zephyr coverage](https://docs.zephyrproject.org/latest/develop/test/coverage.html)
- [V] Target coverage (`CONFIG_COVERAGE` + `CONFIG_COVERAGE_DUMP`, data in RAM dumped over console) is "currently enabled only for QEMU emulation of embedded targets" and may crash small-RAM devices. — [Zephyr coverage](https://docs.zephyrproject.org/latest/develop/test/coverage.html)

### Inferences
- [I] On the Apple Silicon Mac the only test layer that runs with no container is a pure-logic library compiled with the host clang and a plain host framework (section 2/3). ztest/`unit_testing`/`native_sim`/bsim all need Linux (Docker Desktop, colima or Lima on the Mac, or the GitHub runner).
- [I] In an arm64 Linux container, 32-bit multilib for x86 does not exist, so `native_sim/native/64` is the likely board variant on the Mac; x86-64 GitHub runners can use plain `native_sim`. Not verified end-to-end; code that assumes 32-bit pointers/`long` behaves differently on the 64-bit variant.
- [I] A reed switch on `native_sim` can be modelled with a `zephyr,gpio-emul` controller in an overlay plus `gpio_emul_input_set_dt()` toggles separated by `k_sleep()`; because CPU time is zero, pulse timestamps are exact in simulated time, which suits cadence/speed maths but hides ISR latency and debounce races.
- [I] Battery ADC paths can be driven through `adc_emul_value_func_set()` replaying a discharge curve.
- [I] Running ztest "integration" suites on `native_sim` in real time is not needed: simulated time means a one-hour ride scenario finishes in seconds.

### Gaps
- No verified recipe (image name, board variant, timings) for Twister on native_sim inside an arm64 container on Apple Silicon.
- Whether Twister's `--enable-asan/--enable-ubsan/--enable-valgrind` flags exist in the pinned version: not on the page read; `CONFIG_ASAN`/`CONFIG_UBSAN` Kconfig route is verified.
- Which Zephyr version `ncs-v3.4.2` corresponds to was not checked.

## 2. Architecture patterns for testable firmware (ports and adapters, pure core, DI, table/property/fuzz/golden/replay tests)

### Takeaway
The best-sourced guidance is plain: test logic on the host, not drivers or hardware; one real module per test with stubs/fakes for the rest; keep tests millisecond-fast; build with coverage and ASan. No source read this session covers property-based testing or fuzzing for firmware, so those items are recommendations from background knowledge, not verified facts.

### Cited Findings
- [V] (pre-2023: 8 Oct 2019, Tyler Hoffman) "Unit test embedded software, not drivers or hardware"; validate hardware with few on-target tests; one real implementation per test, others replaced by stubs/fakes/mocks; tests should take milliseconds, one second worst case; "A test called TestEverything is an anti-pattern"; do not rewrite existing code just to add tests; "No matter what anyone says, the framework you use does not matter."; "code coverage doesn't measure the different behaviors a code path could take". — [Interrupt: Unit Testing Basics](https://interrupt.memfault.com/blog/unit-testing-basics)
- [V] Same article: stub = canned return; fake = working simpler implementation (RAM key/value store, littlefs `emubd`); mock = test-controlled with call verification; a fake mutex that counts lock/unlock caught a missing unlock; use `make lcov` and `-fsanitize=address`; wrap C headers in `extern "C"` for C++ frameworks. — [Interrupt: Unit Testing Basics](https://interrupt.memfault.com/blog/unit-testing-basics)
- [V] (pre-2023) Mocks are most useful for failure paths that rarely or never happen on real hardware; using mocks everywhere becomes "cumbersome and verbose" (search-result summary). — [Interrupt: Unit Testing with Mocks](https://interrupt.memfault.com/blog/unit-test-mocking)
- [V] ztest has first-class value-parameterised tests (`ZTEST_P`), i.e. table-driven tests, and FFF for fakes. — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] Zephyr's own example app keeps reusable code as a library with tests under `tests/lib/...` driven by Twister, separate from `app/`. — [ncs-example-application](https://github.com/nrfconnect/ncs-example-application)

### Inferences
- [I] Ports-and-adapters for this project: a `core/` library with no `<zephyr/...>` includes (pulse → speed/cadence/power maths, knob-level state machine, BLE payload encoders for CSC/CPS/FTMS, Matter attribute ↔ level mapping, journal encoding), taking time as an argument (`uint32_t now_ms` or a clock function pointer) and I/O through small interfaces. Thin adapters own GPIO ISR, ADC, BLE GATT, Matter callbacks, settings.
- [I] Compile `core/` three ways: target (arm-zephyr-eabi), host macOS clang (fast TDD loop, ASan/UBSan, coverage, fuzz), and Linux `native_sim` ztest (integration with emulated GPIO/ADC). This is the only way to keep the inner loop on the Mac container-free given section 1.
- [I] Golden vectors: encode known inputs and compare bytes against vectors derived from the Bluetooth SIG service specifications; decode the same bytes in the Mac HIL script with an independent parser.
- [I] Trace replay: feed recorded reed-switch timestamps (CSV; the repo already has spin-down runs) through the core and assert on outputs/tolerances; this doubles as a regression corpus.
- [I] Property-based options for C/C++ are RapidCheck (C++), theft (C); fuzzing with clang libFuzzer + ASan/UBSan on any parser or state machine that consumes external bytes (BLE control-point writes). Not verified this session; Apple's bundled clang historically lacks libFuzzer, Homebrew LLVM provides it (unverified).
- [I] James Grenning's "Test-Driven Development for Embedded C" (2011, pre-2023) is the standard reference for dual-targeting and link-time/function-pointer seams; not consulted this session.

### Gaps
- No source read for RapidCheck/theft/libFuzzer status in 2026, nor for Grenning's text; treat as background.
- No Interrupt article specific to Zephyr ztest/Twister was found in the search performed.

## 3. Testing C++ application code: ztest vs GoogleTest/Catch2/doctest; how Nordic's Matter samples test

### Takeaway
Nordic's Matter samples in NCS v3.4.2 carry no unit tests of their own, only `sample.yaml` build scenarios; NCS's documented unit-test stack is Unity + CMock, and upstream Matter has a separate nrfconnect test driver. For a pure-logic core a host C++ framework is the simpler choice, and Twister can still run GoogleTest via its `gtest` harness.

### Cited Findings
- [V] In `sdk-nrf` v3.4.2 every Matter sample directory (`template`, `light_bulb`, `light_switch`, `contact_sensor`, `thermostat`, `window_covering`, ...) contains only `sample.yaml`; a tree search for paths containing both "matter" and "test" returns only documentation, and `tests/subsys/` has no Matter directory. — [sdk-nrf v3.4.2 samples/matter](https://github.com/nrfconnect/sdk-nrf/tree/v3.4.2/samples/matter), [sdk-nrf v3.4.2 tests/subsys](https://github.com/nrfconnect/sdk-nrf/tree/v3.4.2/tests/subsys)
- [V] NCS ships a Unity/CMock harness and example (`tests/unity/example_test` with `uut/`, `foo/`, `testcase.yaml`, `unity_cfg.yaml.template`, `wrap_test`). — [sdk-nrf v3.4.2 tests/unity](https://github.com/nrfconnect/sdk-nrf/tree/v3.4.2/tests/unity)
- [V] Nordic's Matter fork contains `src/test_driver/nrfconnect` (CMakeLists, `main/runner.cpp`, `prj.conf`, `sysbuild.conf`), the upstream driver for running Matter SDK unit tests on the nrfconnect platform. — [sdk-connectedhomeip v3.4.2](https://github.com/nrfconnect/sdk-connectedhomeip/tree/v3.4.2/src/test_driver/nrfconnect)
- [V] Twister lists `gtest` among supported harnesses. — [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html)
- [V] CppUTest tests C from C++ with `extern "C"`; framework choice "does not matter" (pre-2023). — [Interrupt: Unit Testing Basics](https://interrupt.memfault.com/blog/unit-testing-basics)

### Inferences
- [I] ztest is C-first; the ztest page read says nothing about C++ support. Using it for C++ code works in practice inside a Zephyr build, but it drags the whole Linux-only toolchain into the inner loop. For a core with no Zephyr includes, doctest/Catch2/GoogleTest (or CppUTest/Unity for C) built with CMake + host clang on macOS is simpler and runs in well under a second.
- [I] Keep ztest for the layer where Zephyr itself is under test with the app: devicetree overlays, GPIO/ADC emulators, settings/NVS on the flash simulator, work queues and timers on `native_sim`.
- [I] Matter glue (cluster callbacks, `AppTask`) is hard to unit-test because it depends on the CHIP stack; keep it thin and test the mapping functions it calls. Nordic's own approach is build-only CI plus on-device/ecosystem testing.

### Gaps
- NCS "Writing tests with Unity and CMock" page body could not be read (page too large); host OS statements and exact commands unverified. — [NCS Unity/CMock page](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/test_and_optimize/test_framework/testing_unity_cmock.html)
- Whether the Matter stack can be built for `native_sim` in NCS v3.4.2 (to run Matter glue on the host) was not checked.

## 4. BLE integration testing without and with hardware

### Takeaway
Without hardware, BabbleSim (`nrf52_bsim`) gives deterministic multi-device BLE tests with the real Zephyr controller, and `native_sim` can attach to a real or virtual HCI controller; both are Linux executables. With hardware, a Mac running Python `bleak` is a workable scripted central but cannot pair programmatically, sees CoreBluetooth UUIDs rather than addresses and cannot do passive scans; Nordic's sniffer officially supports the nRF52840 Dongle/DK, not the XIAO.

### Cited Findings
**Simulation**
- [V] `nrf52_bsim` simulates an nRF52833 SoC using BabbleSim for the radio and the native simulator for the CPU; models RADIO, TIMER, RTC, GPIO/GPIOTE, PPI, NVMC, RNG, TEMP, UART(E), AES CCM/ECB, AAR, CLOCK, EGU, FICR, UICR; uses the same drivers as the nRF52 DKs; "unlimited RAM and flash for code"; time is simulated and "fully deterministic by design". Needs a 32-bit host C library; executables are Linux native applications. — [nrf52_bsim](https://docs.zephyrproject.org/latest/boards/native/nrf_bsim/doc/nrf52_bsim.html)
- [V] Setup: `west config manifest.group-filter -- +babblesim`, `west update`, `make everything -j 8` in `tools/bsim`, set `BSIM_OUT_PATH` and `BSIM_COMPONENTS_PATH`. Run: `./bs_nrf52_bsim_..._peripheral_hr -s=trial_sim -d=0 &`, central with `-d=1`, then `./bs_2G4_phy_v1 -s=trial_sim -D=2 -sim_length=10e6`. — [nrf52_bsim](https://docs.zephyrproject.org/latest/boards/native/nrf_bsim/doc/nrf52_bsim.html)
- [V] The pinned Zephyr tree has `tests/bsim/bluetooth/host/gatt` and the helper library `tests/bluetooth/common/testlib` (bt_testlib); Twister has a `bsim` harness. — [sdk-zephyr ncs-v3.4.2 tests/bsim](https://github.com/nrfconnect/sdk-zephyr/tree/ncs-v3.4.2/tests/bsim/bluetooth/host), [testlib](https://github.com/nrfconnect/sdk-zephyr/tree/ncs-v3.4.2/tests/bluetooth/common/testlib), [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html)
- [V] `native_sim` + real controller: "a Bluetooth controller needs to be exported from the host OS (Linux)"; run with `--bt-dev=hci0`; needs recent Linux kernel and BlueZ. Virtual controller: native_sim connects to an HCI H4 TCP server provided by Google's Bumble (`--bt-dev=127.0.0.1:1234`), intended for automated connectivity tests. A board flashed with Zephyr's HCI UART / HCI USB sample can serve as the controller. HCI tracing with `btmon`; on target `CONFIG_BT_DEBUG_MONITOR_UART` / `CONFIG_BT_DEBUG_MONITOR_RTT`. — [Zephyr Bluetooth tools](https://docs.zephyrproject.org/latest/services/connectivity/bluetooth/bluetooth-tools.html)

**Mac as scripted central (bleak)**
- [V] On macOS bleak identifies devices by CoreBluetooth UUID, not address ("CoreBluetooth doesn't scan for other devices via Bluetooth address"); the UUID is specific to the scanning Mac. `scanning_mode="passive"` is unsupported. — [bleak macOS backend](https://bleak.readthedocs.io/en/latest/backends/macos.html)
- [V] "There is no pairing functionality implemented in macOS right now": `pair()`/`unpair()` raise `NotImplementedError`, `pair=True` is silently ignored; macOS prompts the user on first access to a protected characteristic, so reads/writes may block. — [bleak macOS backend](https://bleak.readthedocs.io/en/latest/backends/macos.html)
- [V] "CoreBluetooth does not differentiate between data from a notification and data from a read"; bleak offers a `notification_discriminator` callback. The first Bluetooth use triggers an OS permission prompt; if denied, `BleakBluetoothNotAvailableError` on every access and it cannot be re-requested programmatically. `mtu_size` is readable; `write_gatt_char(..., response=False)` for write-without-response. — [bleak macOS backend](https://bleak.readthedocs.io/en/latest/backends/macos.html)

**Sniffer / spare board**
- [V] Nordic lists nRF52840 DK, nRF52840 Dongle, nRF52833 DK, nRF52 DK (and nRF51 DK/Dongle) as nRF Sniffer for Bluetooth LE hardware (search-result summary of the page). — [Nordic nRF Sniffer supported kits](https://docs.nordicsemi.com/r/bundle/nrfutil/page/nrfutil-ble-sniffer/guides/requirements.html/supported-development-kits-and-dongles)
- [V] (pre-2023, c. late 2021) Adafruit's guide flashes `sniffer_nrf52840dongle_4.1.0.uf2` by UF2 drag-and-drop onto boards with the Adafruit nRF52 bootloader (Feather nRF52840 Express, nRF52840 USB Key); it links `s140_nrf52_6.1.1_softdevice.uf2` under a warning; the device enumerates as 1915:522a; Wireshark needs Python 3 + pyserial and Nordic's extcap files copied into the extcap folder. The guide does not mention the Seeed XIAO or macOS. — [Adafruit BLE sniffer guide](https://learn.adafruit.com/ble-sniffer-with-nrf52840.md?view=all)

### Inferences
- [I] The XIAO nRF52840 uses the same Adafruit bootloader family, so the Adafruit-hosted sniffer UF2 may run on the spare board (USB is on-chip; LED pins differ), but nobody was found confirming it; the SoftDevice version mismatch (XIAO ships S140 v7, the guide links v6.1.1) is the main risk. Treat as a 30-minute experiment, with the fallback of buying an nRF52840 Dongle (officially supported and also the standard OTBR RCP).
- [I] The spare XIAO as a reed-switch pulse generator is straightforward: a small Zephyr app driving a GPIO (through an open-drain/optocoupler or direct 3.3 V logic into the bridge's input) from a hardware TIMER + GPIOTE/PPI gives microsecond-level jitter; a USB CDC shell sets rate/pattern so a Mac script can command "60 rpm for 30 s, then stop" and compare with what `bleak` receives.
- [I] bsim is of limited value for this project beyond a smoke test of GATT layout: the Apple Watch/iPhone peer behaviour is the risk, and that cannot be simulated. The CSC/FTMS encoders are better covered by golden vectors.
- [I] bleak cannot set connection interval, PHY or request a specific MTU on macOS (CoreBluetooth exposes none of these); peripheral-side `bt_conn_le_param_update()` plus logging the negotiated parameters is the way to observe them. Not stated on the bleak page read.
- [I] macOS caches GATT databases for bonded/known peripherals; after changing the GATT table during development, toggling Bluetooth or supporting Service Changed is usually needed. Not verified this session.

### Gaps
- No source on bleak GATT caching or connection-parameter control on macOS.
- No confirmation that the spare XIAO can run the nRF Sniffer, the nRF 802.15.4 sniffer, or an OpenThread RCP image via UF2.
- Whether NCS v3.4.2 can build the app for `nrf52_bsim` together with Matter/OpenThread was not checked (bsim 802.15.4 support not covered on the page read).

## 5. Matter testing: chip-tool, test event triggers, virtual devices, Apple Home

### Takeaway
chip-tool builds from source on macOS (Nordic ships prebuilt binaries for Linux only) and needs Apple's "Bluetooth Central Matter Client Developer mode" profile for BLE pairing; one developer got chip-tool to commission a Thread device onto a HomePod's Thread network by reading the dataset with `THClient.preferredCredentials()` and passing it as `hex:<dataset>`. NCS test event triggers give scripted reboot, factory reset, watchdog and crash injection over Matter itself.

### Cited Findings
- [V] NCS: CHIP Tool is the default controller; "For Linux only - Use the prebuilt tool package"; "For both Linux and macOS - Build it manually from the source files"; "To use CHIP Tool for macOS you need to have the appropriate Apple profile installed"; "recommended for testing and development purposes only". — [NCS Matter tools](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/getting_started/tools.html)
- [V] Upstream: "Pairing Matter Accessory using Open Source Matter Darwin chip-tool and iOS chip-tool will require installing the Bluetooth Central Matter Client Developer mode profile on MacOS or iOS/iPadOS"; the profile expires automatically after some time; a test iCloud account is "highly recommended"; Thread devices need a HomePod mini / Apple TV 4K or other Thread-capable hub; the repo also contains `examples/darwin-framework-tool`. — [connectedhomeip darwin.md @ v3.4.2](https://github.com/nrfconnect/sdk-connectedhomeip/blob/v3.4.2/docs/guides/darwin.md)
- [V] chip-tool build: `./scripts/examples/gn_build_example.sh examples/chip-tool BUILD_PATH`; source "can be compiled on Linux (amd64/aarch64) or macOS". — [NCS chip-tool guide](https://nrfconnectdocs.nordicsemi.com/ncs/latest/matter/_sources/chip_tool_guide.md.txt)
- [V] Commissioning commands: `chip-tool pairing ble-thread <node_id> hex:<operational_dataset> <pin_code> <discriminator>`; `pairing code-thread 1 hex:<dataset> <manual_code>`; `pairing code <node_id> <payload>`; `pairing onnetwork <node_id> <pin_code>`. The IP network (e.g. Thread via OTBR) must be up first; OTBR dataset via `sudo ot-ctl dataset active -x`. State in `/tmp/chip_tool_config.ini` (`--storage-directory` to move it). `pairing unpair <node_id>`. Interactive mode `chip-tool interactive start` for subscriptions. `--trace_file`, `--trace_log 1`. — [chip-tool guide](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html), [NCS chip-tool guide](https://nrfconnectdocs.nordicsemi.com/ncs/latest/matter/_sources/chip_tool_guide.md.txt)
- [V] Multi-admin: `chip-tool pairing open-commissioning-window <node_id> <option> <window_timeout> <iteration> <discriminator>` (option 1 = enhanced), then the second admin uses the printed code with `pairing code`. — [chip-tool guide](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html)
- [V] Apple Thread network + chip-tool (Mar 2025, single poster, no Apple reply): dataset read in an iOS app with `THClient().preferredCredentials()` → `activeOperationalDataSet`; commissioning first failed at ThreadSetup because the `hex:` prefix was missing; afterwards "I was successfully able to add my ESP32-H2 into the Home Pod Thread network." — [Apple Developer Forums 775837](https://developer.apple.com/forums/thread/775837)
- [V] (pre-2023) An older report: BLE commissioning of an nRF52840 DK Thread device with chip-tool failed on macOS 12.4 while working on Ubuntu (search-result summary). — [connectedhomeip #13303](https://github.com/project-chip/connectedhomeip/issues/13303)
- [V] Test event triggers: based on `generaldiagnostics test-event-trigger`; `CONFIG_MATTER_TEST_EVENT_TRIGGERS` (default on in Matter samples), `CONFIG_MATTER_TEST_EVENT_TRIGGERS_REGISTER_DEFAULTS`, `CONFIG_MATTER_TEST_EVENT_TRIGGERS_MAX`; enable key `CONFIG_CHIP_DEVICE_ENABLE_KEY`, default `00112233445566778899AABBCCDDEEFF` when factory data is not used. Defaults: factory reset `0xFFFFFFFF0000xxxx` (delay ms), reboot `0xFFFFFFFF1000xxxx`, block Matter thread `0xFFFFFFFF2000xxxx` and block main thread `0xFFFFFFFF3000xxxx` (seconds; need `CONFIG_MATTER_WATCHDOG=y`), crash `0xFFFFFFFF60000000` (needs diagnostic-logs crash logs), OTA query. Custom: `Nrf::Matter::TestEventTrigger::Instance().RegisterTestEventTrigger(id, trigger)`. Send: `./chip-tool generaldiagnostics test-event-trigger hex:00112233445566778899AABBCCDDEEFF 0xFFFFFFFF10000005 1 0`. Must be deactivated after certification (all-zero key or `CONFIG_MATTER_TEST_EVENT_TRIGGERS=n`). — [NCS Matter test event triggers](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/end_product/test_event_triggers.html)
- [V] Other NCS Matter tools: nRF Sniffer for 802.15.4, nRF Thread Topology Monitor, ZAP (`west zap-gui`, `zap-generate`), `chip-cert`, Matter Quick Start and Cluster Editor apps, Online Power Profiler for Matter over Thread (supports nRF52840). — [NCS Matter tools](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/getting_started/tools.html)
- [V] Virtual devices: Nordic's Matter fork has `examples/all-clusters-app/linux` and `examples/lighting-app/linux` (no `darwin` app directory in the listing); upstream docs include `docs/platforms/nrf/nrfconnect_examples_cli.md` for the Matter shell. matter.js devices are reported tested with Apple Home, and a GitHub discussion reports the example device on a Raspberry Pi commissioning into Apple Home without issues (search-result summaries). — [sdk-connectedhomeip v3.4.2 examples](https://github.com/nrfconnect/sdk-connectedhomeip/tree/v3.4.2/examples), [matter.js discussion 695](https://www.github.com/project-chip/matter.js/discussions/695)
- [V] Development devices show an "Uncertified Accessory" warning in Apple Home; tap "Add Anyway" (Silicon Labs guide, search-result summary). — [Silicon Labs Apple Home demo](https://docs.silabs.com/aliro/2.0.0/aliro-getting-started-overview/03-apple-home-demo)

### Inferences
- [I] Lowest-effort scripted access from the Mac: commission the bridge into Apple Home normally (iPhone, BLE, Apple border router), then in Home choose the accessory's "Turn On Pairing Mode" and run `chip-tool pairing code <node> <code>` on the Mac. This adds chip-tool as a second fabric over IPv6 with no BLE profile, no Thread dataset and no OTBR; the Mac reaches the Thread device through the Apple border router's advertised route on the LAN. From there `levelcontrol read/subscribe`, test event triggers and reboot loops can be scripted. Not verified end-to-end this session.
- [I] An OpenThread Border Router with an nRF52840 RCP is therefore optional, not required; it becomes useful for packet-level Thread debugging or tests isolated from the home network. Getting the Apple dataset needs a signed iOS app with the ThreadNetwork entitlement (the forum post does not mention the entitlement).
- [I] Prototyping how Apple Home renders a device type without the board: run a matter.js example device (Node.js on the Mac, Matter over Wi-Fi/Ethernet, mDNS on the same LAN), scan its QR code in Home, "Add Anyway". Remove with Home → accessory settings → Remove Accessory, then delete the example's storage directory so the next run starts uncommissioned. This is the fastest way to answer the open "does level 1–16 render usably as a dimmable light/fan" question from the sibling Matter notes.
- [I] The Linux `chip-lighting-app` / `all-clusters-app` are Linux builds; on the Mac they would need a container with host networking for mDNS/IPv6, which Docker Desktop for Mac does not provide cleanly, so matter.js is the more practical virtual device on macOS.
- [I] `python-matter-server` (Home Assistant) is Linux-oriented and adds little over chip-tool for this project.

### Gaps
- matter.js examples README could not be fetched (path moved; 404), so exact commands (`npx`/`npm run`), storage flags and current Node version requirements are unverified.
- No verified report of chip-tool on macOS 26/27 doing BLE-Thread commissioning; the only data points are a 2022 failure and a 2025 success with an ESP32-H2.
- NCS Matter shell (`matter` commands) page was not read; command list unverified beyond the doc file's existence.
- Whether Apple Home's "Turn On Pairing Mode" works for uncertified test-VID accessories was not verified.

## 6. Continuous integration on GitHub Actions for an out-of-tree NCS application

### Takeaway
Nordic's own template (`ncs-example-application`) shows the whole pattern: resolve the toolchain bundle id, run in `ghcr.io/nrfconnect/sdk-nrf-toolchain:<id>`, `west init -l` + shallow `west update`, then Twister builds the app and runs the tests, uploading firmware as artefacts. Build minutes, caching gains and size tracking for a Matter build were not found in any source.

### Cited Findings
- [V] `build-using-docker.yml` (repo pushed Oct 2026): job 1 on `ubuntu-24.04` does `pip install west`, `west init -l example-application`, `west update -o=--depth=1 -n nrf`, then `IMAGE_TAG=$(./nrf/scripts/print_toolchain_checksum.sh)`; job 2 runs in `container: ghcr.io/nrfconnect/sdk-nrf-toolchain:${IMAGE_TAG}` with `shell: bash` (needed for toolchain env vars), `west update -o=--depth=1 -n`, `west twister -T app -v --inline-logs --integration`, uploads `twister-out/**/zephyr/zephyr.hex` with `actions/upload-artifact@v4`, then `west twister -T tests -v --inline-logs --integration`. — [ncs-example-application workflow](https://github.com/nrfconnect/ncs-example-application/blob/main/.github/workflows/build-using-docker.yml)
- [V] The same repo also has `build-using-toolchain-bundle.yml` (no Docker) and a test scenario file using `integration_platforms` and `extra_args` variants. — [ncs-example-application](https://github.com/nrfconnect/ncs-example-application)
- [V] Twister writes JUnit (`twister_report.xml`), `twister.json`, coverage HTML/JSON and `twister_footprint.json` (with `--footprint-report`), all suitable as CI artefacts. — [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html), [Zephyr coverage](https://docs.zephyrproject.org/latest/develop/test/coverage.html)

### Inferences
- [I] Suggested jobs: (a) host core tests on the runner with plain CMake + ASan/UBSan + coverage (seconds); (b) `west twister -p native_sim --coverage` for ztest integration (x86-64 runner, plain 32-bit `native_sim` works there); (c) target build for `xiao_ble` producing UF2, with `git describe` embedded via Zephyr's `VERSION` file / `APP_VERSION` and `CONFIG_BUILD_OUTPUT_UF2`; (d) size gate comparing `zephyr.elf` section sizes or `rom_report`/`twister_footprint.json` against a committed budget, failing on growth above a threshold. This matters because the sibling toolchain notes put release Matter builds at 554–627 kB of 784–788 kB available.
- [I] Cache the west workspace (`nrf`, `zephyr`, `modules`, keyed on `west.yml` hash) with `actions/cache`; the Matter module and its submodules dominate `west update` time. A cold Matter build is on the order of several minutes on a 4-core runner; GitHub-hosted private-repo minutes are billed, so run the target build on pushes to `develop` and PRs only. Numbers are estimates, not sourced.
- [I] `zephyrproject-rtos/action-zephyr-setup` targets upstream Zephyr SDK installs; for NCS the Nordic toolchain image is the supported route.

### Gaps
- No measured CI duration for an NCS v3.4.x Matter build on GitHub-hosted runners.
- Zephyr footprint tooling details (`west build -t rom_report`, `ram_report`, `--footprint-threshold`, bloaty integration) were not read this session; only `--footprint-report` is verified.
- Docker image size and pull time for `sdk-nrf-toolchain` not found.

## 7. Static and dynamic analysis on Mac/CI

### Takeaway
Zephyr's SCA framework runs analysers as part of `west build` via `-DZEPHYR_SCA_VARIANT=<tool>`; CodeChecker is the umbrella that drives Clang-Tidy, Clang Static Analyzer and Cppcheck. ASan/UBSan are first-class on `native_sim`, but stack analysis and stack protection are explicitly unavailable there and must be done on target.

### Cited Findings
- [V] Native SCA tools: Clang static analyzer, CodeChecker, Coverity, Parasoft C/C++test, devicetree diagnostics (`dtdoctor`), ECLAIR, GCC static analysis, IAR C-STAT, include-what-you-use, Polyspace, Sparse. Enabled with `-DZEPHYR_SCA_VARIANT=<tool>` (CMake arg or environment variable); custom tools via `<sca_root>/cmake/sca/<tool>/sca.cmake` and `SCA_ROOT`. — [Zephyr SCA](https://docs.zephyrproject.org/latest/develop/sca/index.html)
- [V] Pinned tree: `west build -b <board> <app> -- -DZEPHYR_SCA_VARIANT=codechecker`; CodeChecker drives Clang-Tidy and Cppcheck among others; options `CODECHECKER_ANALYZE_JOBS`, `CODECHECKER_ANALYZE_OPTS`, `CODECHECKER_CONFIG_FILE`, `CODECHECKER_EXPORT`, `CODECHECKER_PARSE_EXIT_STATUS`, `CODECHECKER_PARSE_SKIP`, `CODECHECKER_STORE`, `CODECHECKER_TRIM_PATH_PREFIX`. Docs for `clang`, `gcc`, `sparse` variants are in the same directory. — [codechecker.rst @ ncs-v3.4.2](https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.2/doc/develop/sca/codechecker.rst), [doc/develop/sca @ ncs-v3.4.2](https://github.com/nrfconnect/sdk-zephyr/tree/ncs-v3.4.2/doc/develop/sca)
- [V] `CONFIG_ASAN` (needs host ASan library) and `CONFIG_UBSAN` on native_sim; gdb and valgrind usable; `CONFIG_NO_OPTIMIZATIONS` for debugging. — [native_sim](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html)
- [V] `CONFIG_THREAD_ANALYZER`, `CONFIG_HW_STACK_PROTECTION`, `CONFIG_STACK_CANARIES` are unsupported on POSIX-arch targets. — [POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html)
- [V] Core dump: `CONFIG_DEBUG_COREDUMP` with backends `..._BACKEND_LOGGING`, `..._BACKEND_FLASH_PARTITION`, `..._BACKEND_NULL`; dump levels `DEBUG_COREDUMP_MEMORY_DUMP_MIN` (faulting thread stack + struct), `_THREADS`, `_LINKER_RAM` (default; all data/bss/noinit); flash backend needs a `coredump_partition` devicetree partition; host tools `scripts/coredump/coredump_serial_log_parser.py` and `coredump_gdbserver.py` (ELF + dump → GDB remote target); `DEBUG_COREDUMP_CRC` detects truncated dumps. — [Zephyr core dump](https://docs.zephyrproject.org/latest/services/debugging/coredump.html)
- [V] Use `-fsanitize=address` on host unit tests (pre-2023). — [Interrupt: Unit Testing Basics](https://interrupt.memfault.com/blog/unit-testing-basics)

### Inferences
- [I] For the pure core on macOS: `-Wall -Wextra -Werror -Wconversion` with clang, plus clang-tidy and cppcheck from Homebrew, directly on the core's `compile_commands.json`; this avoids fighting Zephyr/Matter headers, which do not compile warning-clean under `-Wextra` (Zephyr's own switch is `CONFIG_COMPILER_WARNINGS_AS_ERRORS`; apply strict flags to app sources only via `target_compile_options`).
- [I] Stack sizing has to be measured on the device: `CONFIG_THREAD_ANALYZER` (+ `CONFIG_THREAD_ANALYZER_AUTO`) printing high-water marks over USB CDC during a soak run, and `CONFIG_ASSERT=y` in debug builds. Matter's flash headroom may force asserts off in release; keep `__ASSERT` for debug and explicit error handling for release.
- [I] With no debug probe, the realistic post-mortem is `DEBUG_COREDUMP_MEMORY_DUMP_MIN` to a small flash partition (the docs' example partition is 4 kB) or NCS's Matter crash-logs feature (`CONFIG_MATTER_DIAGNOSTIC_LOGS_CRASH_LOGS`, named on the test-event-trigger page), retrieved later over USB shell or Matter Diagnostic Logs. Flash cost not measured.

### Gaps
- GCC `-fanalyzer` variant name and options, `-fstack-usage`/`puncover` workflows and `CONFIG_ASSERT` levels were not read this session.
- Whether Cortex-M coredump flash backend fits the XIAO partition layout with the UF2 bootloader (storage is only 32 kB at 0xEC000 per sibling notes) is unresolved.
- Flash/RAM cost of coredump and Matter crash logs on nRF52840 not found.

## 8. Field diagnostics with no debugger attached

### Takeaway
Few sourced specifics were found beyond Zephyr's reset-cause API, the coredump backends and NCS's Matter diagnostic/crash-log and test-trigger hooks; the design below is mostly inference and should be costed in flash before adoption.

### Cited Findings
- [V] `hwinfo_get_reset_cause()` returns OR'd reset-cause flags (watchdog, POR, ...) that persist until `hwinfo_clear_reset_cause()`; `hwinfo_get_supported_reset_cause()` reports what a SoC supports (search-result summary of API docs). — [Zephyr hwinfo API](https://docs.zephyrproject.org/latest/doxygen/html/group__hwinfo__interface.html)
- [V] NCS Matter offers a Diagnostic Logs cluster with crash logs (`matter-diagnostic-logs` snippet or `CONFIG_MATTER_DIAGNOSTIC_LOGS_CRASH_LOGS=y`) and a Matter watchdog (`CONFIG_MATTER_WATCHDOG`), both exercisable through test event triggers. — [NCS Matter test event triggers](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/end_product/test_event_triggers.html)
- [V] Coredump to a flash partition or to the log backend, with CRC. — [Zephyr core dump](https://docs.zephyrproject.org/latest/services/debugging/coredump.html)
- [V] Sibling research: USB CDC is the XIAO's default console and Nordic's Matter overlays disable USB to save power. — see `toolchain_board.md` section 3 in this folder (source: [Zephyr XIAO BLE board doc](https://docs.zephyrproject.org/boards/seeed/xiao_ble/doc/index.html))

### Inferences
- [I] Minimum useful kit, cheapest first: (1) boot counter + last reset cause + last fault PC/LR in a `__noinit` struct with magic/CRC (survives soft reset and watchdog, not power loss) mirrored to settings/NVS only when it changes; (2) a tiny fixed-size event journal (state transitions, BLE connect/disconnect reasons, Thread role changes, battery mV) in RAM, flushed to NVS/ZMS on orderly shutdown or fault; (3) one read-only custom GATT "diagnostics" characteristic (or a Matter manufacturer-specific attribute) exposing counters, readable from the Mac with `bleak` or `chip-tool`; (4) USB CDC logging enabled only when VBUS is detected (nRF `USBREGSTATUS`/USB power events), with the USB stack left uninitialised otherwise so sleep current is unchanged.
- [I] mcumgr/SMP over BLE would give log and stat retrieval plus DFU but costs tens of kB of flash and overlaps Matter OTA; with the tight budget and a UF2 bootloader it is hard to justify. No size figure was sourced.
- [I] Flash writes for the journal should be rate-limited and batched; NVS/ZMS writes wake the HFCLK briefly and cost little energy, but a per-pulse write pattern would wear the 32 kB storage area and add current.
- [I] The same counters make soak tests self-reporting: the HIL script reads them before and after and asserts "resets == 0, faults == 0".

### Gaps
- No sources read on Zephyr retained memory (`zephyr,retained-ram`), FCB vs NVS vs ZMS trade-offs, mcumgr flash cost, or VBUS-gated USB in NCS; all of the above is background knowledge.
- No measurement of sleep-current impact of any diagnostic option.

## 9. Soak and fault-injection testing; pass/fail thresholds

### Takeaway
No authoritative source defining soak durations or pass/fail thresholds for BLE/Thread devices was found. What is sourced are the injection hooks: Matter test event triggers for reboot, factory reset, thread blocking (watchdog) and deliberate crash, Ztress for concurrency, and deterministic simulated time for long scenarios on the host.

### Cited Findings
- [V] Remote fault injection over Matter: reboot (`0xFFFFFFFF1000xxxx`), factory reset, block Matter thread / block main thread for N seconds to prove the watchdog, forced crash to prove crash-log capture. — [NCS Matter test event triggers](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/end_product/test_event_triggers.html)
- [V] chip-tool interactive mode holds subscriptions open for long-running observation; `--trace_file` records message traces. — [NCS chip-tool guide](https://nrfconnectdocs.nordicsemi.com/ncs/latest/matter/_sources/chip_tool_guide.md.txt)
- [V] Ztress (`ZTRESS_EXECUTE` with thread/timer contexts, `ztress_set_timeout()`) for stress-testing shared code paths. — [ztest](https://docs.zephyrproject.org/latest/develop/test/ztest.html)
- [V] native_sim runs minutes of simulated time per wall-clock second and is reproducible, so multi-hour logical soaks (counter wrap, timer rollover) can run in CI. — [POSIX arch](https://docs.zephyrproject.org/latest/boards/native/doc/arch_soc.html)
- [V] Sibling research records Apple hubs taking 10–18 minutes to re-establish CASE after an accessory reboot, which any reboot-cycle pass criterion must allow for. — see `matter_thread_apple_home.md` section 4 in this folder

### Inferences
- [I] A workable solo-project soak rig: spare XIAO generates reed pulses on a schedule; a Mac Python script (bleak) connects, subscribes, checks decoded speed/cadence against the commanded pulse rate within a tolerance, disconnects and reconnects N times; in parallel chip-tool (second fabric) subscribes to the level attribute, writes levels, and fires reboot triggers. Everything logs to CSV with timestamps.
- [I] Pass/fail criteria have to be chosen by the project; reasonable starting points: zero unexpected resets and zero faults (from the diagnostic counters) over 24–72 h; 100 % of N≥200 BLE reconnects succeed within a stated time; no lost notifications beyond a set rate; Matter command success ≥ a stated percentage with bounded latency; heap/stack high-water marks flat between hour 1 and hour N; journal shows no Thread detach longer than a threshold; battery drain within the power budget.
- [I] Power-cycling and brown-out need hardware the project lacks (a USB power switch or a MOSFET driven by the spare board on the battery line; a bench supply for brown-out ramps). The spare XIAO can at least gate the DUT's 3V3/battery input through a MOSFET for scripted hard power cycles, which also tests NVS/settings integrity under sudden loss.
- [I] Radio interference in a home is uncontrolled; the practical test is running the soak next to the Wi-Fi router and during real rides with the watch connected, and counting Thread retransmissions/BLE supervision timeouts via the journal. The sibling Matter notes cite Nordic's coexistence figure (100 ms BLE interval for under 10 % Thread retransmissions) as the reference point.
- [I] On the host, fault injection is cheap: FFF fakes returning errors from flash/settings/BT APIs, and table-driven tests for every error branch; this is where most "impossible on hardware" paths get covered.

### Gaps
- No published thresholds or soak procedures from Nordic, CSA or Bluetooth SIG were found in this session's searches; the criteria above are proposals.
- No source on brown-out simulation rigs or on `CONFIG_BT`/OpenThread counters suitable as soak metrics.
