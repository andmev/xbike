# Bluetooth: compliance with Apple's Accessory Design Guidelines

Audit of the bridge's Bluetooth LE side against Apple's *Accessory Design Guidelines for Apple Devices*, Release
R32 Update 1 (2026-10-30), chapters 57 (Bluetooth LE) and 33 (battery), as listed rule by rule in
`research_notes/Xbike bridge firmware research/apple_integration_2026.md` §4. Package R7 (`tasks/fw3r.md`),
2026-11-30.

Rule ids (A, C, D, P, G, B) are the report's. Levels: **shall** = required, **should** = "the full implications
shall be understood before choosing a different course", **may** = optional, **info** = a statement, not a rule.

Status:

- **complies**: evidence in the code, a compile-time check, or the built `.config` (quoted). Nothing is marked
  complies on assumption. Where the code is right but the radio's behaviour was not observed, the row says so and
  the check is in [Hardware checks](#hardware-checks).
- **fixed**: did not comply before this change; does now.
- **deviation**: a deliberate, documented departure from a *should*.
- **n/a**: the rule does not apply, with the reason.

Paths are relative to `firmware/app/` unless they start with `firmware/`, `tools/` or `docs/`.
`ble_cycling_zephyr.cpp` = `src/adapters/ble_cycling_zephyr.cpp`; `gatt_tables.c` = `src/adapters/ble/gatt_tables.c`.
Host tests: `firmware/app/tests/host/` (`firmware/scripts/test_app_host.sh`); core tests: `firmware/core/test/`
(`firmware/scripts/test.sh`).

## Summary

| Status | Count | Rows |
|---|---|---|
| complies | 24 | A1 A2 A3 A4 A6 A7 A9 A10, C1 C3 C4 C5 C6 C7 C8 C9 C10 C11, D2, P2 P3, G2 G3 G7 |
| fixed in this change | 6 | A5 (TX Power Level), C12 (Watch interval rule), D1 (data length extension), G4 (DIS fields), B1 (Battery Level Status), B3 (notification rule) |
| deviation | 3 | A8 (only the cycling services are advertised), D3 (MTU 65, not ≥ the central's request), G1 (Device Name read-only) |
| n/a | 9 | C2 C13 C14, P1 P4, G5 G6, B2 B4 |

## Audit table

### Advertising (ADG 57.1-57.5)

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| A1 | Bluetooth 4.0 or later | shall | nRF52840 with Nordic's SoftDevice Controller (`prj.conf` `CONFIG_BT_LL_SOFTDEVICE=y`), a Bluetooth 5.x controller | complies | build configuration |
| A2 | Peripheral or Broadcaster role | should | `prj.conf` `CONFIG_BT_PERIPHERAL=y`; built `.config`: `# CONFIG_BT_CENTRAL is not set`, `# CONFIG_BT_OBSERVER is not set` | complies | build configuration |
| A3 | Advertise on all three channels 37, 38, 39 in each event | should | `ble_cycling_zephyr.cpp` `kAdvOptions = BT_LE_ADV_OPT_CONN` (no `BT_LE_ADV_OPT_DISABLE_CHAN_3x`), used in `run_adv()` | complies (code; the on-air channel use was not sniffed) | `static_assert` on `kAdvOptions` (ble_cycling_zephyr.cpp, "advertise on channels 37, 38 and 39") |
| A4 | ADV_IND / ADV_NOCONN_IND / ADV_SCAN_IND; no ADV_DIRECT_IND | should | `run_adv()`: `options = kAdvOptions` (connectable legacy = ADV_IND), `peer = nullptr` (undirected); `.config`: `# CONFIG_BT_EXT_ADV is not set` | complies | `static_assert`: no `BT_LE_ADV_OPT_DIR_MODE_LOW_DUTY`, no `BT_LE_ADV_OPT_EXT_ADV` |
| A5 | Advertising data contains at least Flags, **TX Power Level**, Local Name, Services | should | `ble_cycling_zephyr.cpp` `kAd[]`: Flags, 16-bit UUIDs, Appearance, **TX Power Level** (new), Complete Local Name. The value is `CONFIG_BT_CTLR_TX_PWR_DBM` (0 dBm), which is what the controller programs (`RADIO_TXP_DEFAULT`, `nrf/subsys/bluetooth/controller/radio_nrf5_txp.h`) as long as `CONFIG_BT_CTLR_TX_PWR_ANTENNA` is 0 | **fixed** | `static_assert(CONFIG_BT_CTLR_TX_PWR_ANTENNA == 0)`; `static_assert` that `kAd` has the layout of `adv_data.h`; host test `test_adv_data.cpp` (exact bytes, signed dBm byte) |
| A6 | Local Name matches the markings, no ':' or ';' | should | `prj.conf` `CONFIG_BT_DEVICE_NAME="Xbike"` | complies (the bike carries no marking to match; the README, the Watch and the box name it "Xbike") | `static_assert(valid_local_name(CONFIG_BT_DEVICE_NAME))`; host test (':' / ';' / empty / too long rejected) |
| A7 | Name and TX Power may be in SCAN_RSP; the device may not scan actively | may | Name and TX Power both in the ADV PDU; the name also in `kSd` | complies | host test `test_adv_data.cpp` (payload) |
| A8 | Primary services always in the advertising PDU; secondary services not | should | Advertised: CSC `0x1816`, CPS `0x1818`. Not advertised: Battery `0x180F`, Device Information `0x180A` (G3 asks for that), Diagnostics (128-bit UUID: 18 more bytes, the packet would be 41 bytes) | **deviation** (deliberate): the services that define the accessory are advertised; the supporting ones are not. Adding `0x180F` would cost 2 bytes (25 of 31) if Apple ever needs it | `static_assert` on the advertised UUIDs |
| A9 | AD structures as length/type/data | should | Zephyr's `bt_data` encoding; the layout is `adv_data.h` | complies | host test (exact bytes); `static_assert` that the AD type codes equal Zephyr's `BT_DATA_*` |
| A10 | 20 ms for at least 30 s, then one of 152.5, 211.25, 318.75, 417.5, 546.25, 760, 852.5, 1022.5, 1285 ms | should | core `firmware/core/include/xbike/adv_policy.h` `AdvConfig`: 32 units (20 ms) for 30 s, then 1636 units (1022.5 ms); `run_adv()` sets min = max = that interval | complies (the board showed fast-then-slow, `docs/firmware-architecture.md` 5.2 [M]) | `static_assert`s on `xbike::AdvConfig{}`; host test `test_adv_data.cpp` (the list in 0.625 ms units, the core's defaults on it) |

Advertising payload with the shipped configuration (23 of 31 bytes):

```
02 01 06                 Flags: LE General Discoverable, BR/EDR not supported
05 03 16 18 18 18        Complete list of 16-bit UUIDs: 0x1816 (CSC), 0x1818 (CPS)
03 19 84 04              Appearance 0x0484 (Cycling: Power Sensor)
02 0A 00                 TX Power Level 0 dBm
06 09 58 62 69 6B 65     Complete Local Name "Xbike"
```

Scan response: `06 09 58 62 69 6B 65` (the name again).

### Connection parameters (ADG 57.6)

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| C1 | If both sides support the Connection Parameters Request procedure, use it | shall | `prj.conf` `CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS=y`: the host requests the parameters 5 s after connecting. Zephyr `subsys/bluetooth/host/conn.c` `send_conn_le_param_update()`: HCI LE Connection Update (= the LL Connection Parameters Request procedure) when both sides have the feature, the L2CAP request otherwise | complies (source read) | `static_assert(IS_ENABLED(CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS))` |
| C2 | Apple does not read the Peripheral Preferred Connection Parameters characteristic | info | PPCP is still exposed (`CONFIG_BT_GAP_PERIPHERAL_PREF_PARAMS=y`, harmless); the active request (C1) is what counts | n/a (information) | — |
| C3 | Peripheral latency ≤ 30 | general | `prj.conf` `CONFIG_BT_PERIPHERAL_PREF_LATENCY=0` | complies | `static_assert(general_violations(...) == 0)`; host test `test_conn_params.cpp` (30 passes, 31 fails) |
| C4 | Supervision timeout 6 s to 18 s | general | `CONFIG_BT_PERIPHERAL_PREF_TIMEOUT=600` (6 s) | complies | as C3 (5.99 s and 18.01 s fail) |
| C5 | Interval min ≥ 15 ms | general | `CONFIG_BT_PERIPHERAL_PREF_MIN_INT=72` (90 ms) | complies | as C3 |
| C6 | Interval min ≤ 2 s | general | 90 ms | complies | as C3 |
| C7 | Interval min a multiple of 15 ms | general | 90 ms | complies | as C3 |
| C8 | Max ≥ min + 15 ms, or max = min = 15 ms | general | `CONFIG_BT_PERIPHERAL_PREF_MAX_INT=96` (120 ms): 120 − 90 = 30 | complies | as C3 |
| C9 | Max × (latency + 1) ≤ 6 s | general | 120 ms × 1 | complies | as C3 |
| C10 | Timeout > max × (latency + 1) × 3 | general | 6 s > 0.36 s | complies | as C3 (strict: equal fails) |
| C11 | Apple Watch: min ≥ 30 ms and a multiple of 30 ms | Watch | 90 ms | complies | `static_assert(watch_violations(...) == 0)`; host test |
| C12 | Apple Watch: max ≥ min + 30 ms, or max = min = 30 ms | Watch | **was 90–105 ms (105 − 90 = 15: the Watch may reject the request); now 90–120 ms** | **fixed** | as C11; a build with the old `CONFIG_BT_PERIPHERAL_PREF_MAX_INT=84` stops with "breaks an Apple Watch rule of ADG 57.6" (tried) |
| C13 | Min = max = 15 ms: some devices (Apple Watch) offer 30 ms | info | not used | n/a (information) | — |
| C14 | HID: down to 11.25 ms | info | no HID | n/a | — |

The project also holds the *maximum* interval to the 15 ms and 30 ms grids (`conn_params.h` P1, P2). The ADG text
states those "multiple of" rules for the minimum only; being stricter costs nothing.

#### Peripheral latency: 0 now, 4 recommended for measurement

Model (`conn_params.h` `events_per_s_x1000`, host-tested): with latency L the peripheral must listen at least in every
(L + 1)-th connection event; an event in which it sends data counts as a listen and restarts that count. The bridge
sends in one event per second (CSC and CPS of a tick leave together). Connection events per second in which the
bridge's radio is on:

| Granted interval | Latency 0 | Latency 4 (recommended) | Latency 8 |
|---|---|---|---|
| 120 ms (8.33 events/s) | 8.33 | 2.47 | 1.81 |
| 90 ms (11.11 events/s) | 11.11 | 3.02 | 2.12 |

So latency 4 cuts the connection events the bridge takes part in by a factor of 3.4–3.7. **This is an event count,
not a power figure**: what an event costs (and therefore the saving in µA) is for the power package R6 to measure.

Rule check (C3, C9, C10 with max 120 ms, timeout 6 s): latency 4 → 120 × 5 = 0.6 s ≤ 6 s, and 6 s > 1.8 s;
latency 8 → 1.08 s, 6 s > 3.24 s. The largest latency the rules allow with these values is 15 (6 s > 5.76 s); 16
fails C10 (test `conn_params: the recommended latency also complies`).

Trade-offs:

- **Notifications are not delayed.** The SoftDevice Controller's default peripheral latency mode is "enable": "the
  peripheral will wake up every time it has data to send, and/or every peripheral latency number of connection
  events" (`nrfxlib/softdevice_controller/include/sdc_hci_vs.h`, `sdc_hci_cmd_vs_peripheral_latency_mode_set`). The
  Zephyr host does nothing with latency itself; it only requests it. A notification still leaves in the next
  connection event (≤ 120 ms), as now.
- **Data from the central waits.** A central's request (a read during discovery, a CCC write, the Watch reading the
  battery) reaches the bridge only when it listens: up to (L + 1) × interval = 600 ms later at latency 4 instead of
  120 ms. Discovery after each connection gets slower by up to that much per round trip while the bridge sends
  nothing; once it notifies every second, every second event is a listen anyway.
- **Link loss and supervision.** The timeout (6 s) is in time, not in events, so a lost link is detected as fast as
  now; the margin is 6 s against 0.6 s of listen gap (10×) at latency 4. The SDC changelog lists a fixed drop "when
  using peripheral latency and a supervision timer that allowed a few chances to receive"
  (`nrfxlib/softdevice_controller/CHANGELOG.rst`, DRGN-21703): our margin is large, but this is the reason to
  measure on hardware before switching.
- **The central decides.** The Watch may grant a different interval or latency 0; the bridge works with whatever
  it is given (B13). What the Watch grants is not known yet (experiment X3).

Hence `CONFIG_BT_PERIPHERAL_PREF_LATENCY=0` stays the default; `kRecommendedLatency = 4` is the value for R6 to
measure (current with a Watch connected, over a ride), with the reconnect behaviour of B3 re-checked.

### Data length and MTU (ADG 57.7, 57.11)

Before this change the built `.config` had `# CONFIG_BT_DATA_LEN_UPDATE is not set`, `CONFIG_BT_BUF_ACL_RX_SIZE=27`,
`CONFIG_BT_L2CAP_TX_MTU=23`: the controller did not support DLE at all and the bridge answered every MTU request
with 23.

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| D1 | Support Data Packet Length Extension | should | `prj.conf` `CONFIG_BT_BUF_ACL_RX_SIZE=69`, `CONFIG_BT_BUF_ACL_TX_SIZE=69`; built `.config`: `CONFIG_BT_DATA_LEN_UPDATE=y`, `CONFIG_BT_CTLR_DATA_LENGTH=y`, `CONFIG_BT_CTLR_DATA_LENGTH_MAX=69`, `CONFIG_BT_AUTO_DATA_LEN_UPDATE=y` (the host writes 69 as the suggested default at start-up, `hci_core.c`) | **fixed** | build configuration |
| D2 | With DLE, perform the length update before the Exchange MTU handshake | shall | The bridge never sends an Exchange MTU Request (`.config`: `# CONFIG_BT_GATT_CLIENT is not set`, so no `CONFIG_BT_GATT_AUTO_UPDATE_MTU`); the Apple device starts it. Whether the controller starts the length update on its own at connection, and so before the central's exchange, is not documented in the SDK | complies for the bridge's own requests; the order against the central's exchange: see hardware check H5 | the debug log prints `data length` and `ATT MTU` lines in the order they complete |
| D3 | As ATT server, select an MTU ≥ the device's request | should | `CONFIG_BT_L2CAP_TX_MTU=65` and RX 69 → the bridge answers 65 (`att.c`: `MIN(BT_L2CAP_RX_MTU, BT_L2CAP_TX_MTU)`) | **deviation**: Apple devices are believed to request 185 or more (not verified). 247 would cost +11.9 kB RAM (measured, below) and still be below a 517 request | — |

Why 69 / 65: one link-layer packet then carries a whole ATT PDU (65 + 4 bytes L2CAP); discovery responses hold
about three times more entries (Read By Group Type with 16-bit UUIDs: 10 instead of 3 per response) and the
512-byte diagnostics journal takes 8 reads instead of 24. Measured RAM, `ble_only-debug`, this change without DLE
→ with 69/65: 66 724 → 68 587 B (+1 863 B, including the two debug log callbacks); with 251/247 instead: 78 589 B
(+11 865 B; three links × six controller TX packets dominate).

### Privacy and pairing (ADG 57.8-57.10)

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| P1 | Be able to resolve a Resolvable Private Address in all situations | should | No bonding, so no central's IRK is ever received; `.config`: `# CONFIG_BT_SMP is not set`, `# CONFIG_BT_CTLR_PRIVACY is not set`. The bridge never filters by peer address (no accept list) and never advertises directed, so there is no situation in which it needs to resolve the central's RPA: any address may connect | n/a (no bonding; no address-based behaviour) | — |
| P2 | No pairing, authentication or encryption needed to discover services and characteristics | should | `gatt_tables.c`: every attribute `BT_GATT_PERM_READ` (CCC: read/write); Zephyr BAS: `BT_GATT_PERM_READ` | complies | code review; `.config` `# CONFIG_BT_SMP is not set` (no encrypted permission could work) |
| P3 | Request pairing only after an Insufficient Authentication error | should | Never pairs (`CONFIG_BT_SMP=n`) | complies | build configuration |
| P4 | Keep distributed keys; delete both sets when pairing is no longer needed | shall (if pairing) | No pairing | n/a | — |

The bridge's own address is a static random address derived from the chip's device ID (`ble_address.h`), so the Watch
finds the same sensor after a reboot or reflash; that is the accessory's identity, not the RPA rule above.

### GATT services (ADG 57.12-57.14)

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| G1 | GAP Device Name; it should be writable | should | `.config` `# CONFIG_BT_DEVICE_NAME_DYNAMIC is not set`: read-only "Xbike" | **deviation** (deliberate): the name is also in the advertising packet and is what the Watch lists; a writable name would need storage, would let any unauthenticated central rename the sensor, and could break A6 | — |
| G2 | Service Changed only if the services can change during the accessory's lifetime | shall | `.config` `CONFIG_BT_GATT_SERVICE_CHANGED=y`. The table is static within one firmware (`CONFIG_BT_GATT_DYNAMIC_DB=n`) but changes with a firmware update: this change adds four characteristics. Zephyr indicates it on a run-time database change (impossible here) or, for bonded peers, after a stored database hash changed (`gatt.c`; needs bonding and `CONFIG_BT_SETTINGS`, both off), so the characteristic is never indicated | complies (exposing it is correct for an updatable table; harmless) | build configuration |
| G3 | Implement the Device Information Service; do not advertise its UUID | shall / should | `gatt_tables.c` `xbike_dis_svc`; not in `kAd` | complies | `static_assert` on the advertised UUIDs (only CSC and CPS) |
| G4 | DIS: Manufacturer (≤ 26), Model (≤ 26), Hardware Revision, Firmware Revision, Software Revision, Serial Number | should | `gatt_tables.c` `xbike_dis_svc`, see [Device Information](#device-information) | **fixed** (Serial, Hardware, Software added) | `BUILD_ASSERT` (26 characters) in `gatt_tables.c`; host test `test_serial_number.cpp` |
| G5 | Using iOS's Battery / Current Time / ANCS: indicate Service Changed | shall (if used) | The bridge uses no service of the iPhone | n/a | — |
| G6 | HID over LE: advertise the HID Service | shall (if HID) | No HID | n/a | — |
| G7 | Minimise ATT requests; handle any error gracefully | should | The bridge is a GATT server only (`# CONFIG_BT_GATT_CLIENT is not set`): it makes no requests. Notification errors are skipped and counted (B1, `NotifyStats`) | complies | host test `test_ble_logic.cpp` (`NotifyStats`) |

#### Device Information

| Characteristic | Value | Source |
|---|---|---|
| Manufacturer Name `0x2A29` | `xbike` | constant, 5 characters |
| Model Number `0x2A24` | `XIAO nRF52840 bridge` | constant, 20 characters |
| Serial Number `0x2A25` | 16 hex digits, for example `D5C77D67A512FA5A` | first 8 bytes of SHA-256(`"xbike-serial-v1"` ‖ FICR device ID), `serial_number.h`; computed at start-up, stored nowhere, so it survives reboots, reflashes and settings wipes. The raw device ID is not exposed |
| Hardware Revision `0x2A27` | `xiao_ble/nrf52840` | `CONFIG_BOARD_TARGET`: the board the image is built for |
| Firmware Revision `0x2A26` | the build version, e.g. `0.3.0` | `XBIKE_FW_VERSION` (git tag), as before |
| Software Revision `0x2A28` | `NCS 3.4.2` | `"NCS " NCS_VERSION_STRING`: the SDK (SoftDevice Controller, Zephyr host) the firmware runs on |

DECISION, firmware versus software: the firmware revision is what this project builds; the software revision is the
platform it runs on. They change independently, and HealthKit's `HKDevice` keeps `firmwareVersion` and
`softwareVersion` apart. Whether the Watch copies these strings into Health is not verified (report, "could not be
verified").

Why SHA-256 for the serial and not the FNV-1a of the address: FNV-1a is a mixing function, not a one-way function;
for an 8-byte input it can be inverted with modest effort. With SHA-256 the serial adds nothing to what the broadcast
address (46 bits of an FNV-1a of the same ID) already reveals.

### Battery (ADG 33)

| # | Rule (short) | Level | Where | Status | Guarded by |
|---|---|---|---|---|---|
| B1 | Battery via Battery Level and **Battery Level Status** (BAS 1.1), iOS/watchOS 26+ | may | `prj.conf` `CONFIG_BT_BAS_BLS=y` (Zephyr's BAS, `zephyr/subsys/bluetooth/services/bas/bas_bls.c`); fed by the core's new `SetBatteryStatus` through `app_thread.cpp` → `BleCycling::set_battery_status` → `battery_status.h` | **fixed** (added) | core test `test_battery_status.cpp`; host test `test_battery_status.cpp`; ztest `spine` (one `SetBatteryStatus` at boot); `static_assert`s that our enum values equal Zephyr's |
| B2 | If Battery Level Status includes the Battery Level, it equals Battery Level | shall | The optional field is not included (`CONFIG_BT_BAS_BLS_BATTERY_LEVEL_PRESENT=n`) | n/a (field absent) | `static_assert(!IS_ENABLED(CONFIG_BT_BAS_BLS_BATTERY_LEVEL_PRESENT))` |
| B3 | Notify a level change only on Battery Level; a power-state change only on Battery Level Status | shall | Level: core `SetBatteryLevel` → `bt_bas_set_battery_level()`, which notifies Battery Level only because the level field is absent from Battery Level Status (with it, Zephyr's `bas.c` would also notify Battery Level Status: the reason for leaving it out). Power state: core `SetBatteryStatus` (sent only when external power, charging or the battery state changes, never for a percent change) → `bt_bas_bls_set_*()` for the changed fields only | **fixed** (new characteristic, built to the rule) | core tests "a percent change alone sends only SetBatteryLevel", "each battery state change … once"; host test `changed_fields` |
| B4 | Characteristic Presentation Format only needed for several BAS instances | info | One BAS (Zephyr adds a CPF to Battery Level anyway; harmless) | n/a | — |

Battery Level Status value (3 bytes, BAS 1.1): flags `0x00` (no optional fields), then the Power State, uint16 LE:

| Bits | Field | What the bridge sends |
|---|---|---|
| 0 | Battery Present | always 1 (DECISION: the product runs from its cell; a missing cell cannot be told from a full one) |
| 1-2 | Wired External Power | 1 on USB (or when the charger reports charging), else 0 |
| 3-4 | Wireless External Power | 0 |
| 5-6 | Charge State | 1 charging; 3 discharging inactive (USB, charger idle); 2 discharging active (on the battery) |
| 7-8 | Charge Level | on the battery: 1 good (core `OK`), 2 low (`WARNING`, < 3.50 V), 3 critical (`NO_FLASH_WRITES` / `LOW_BATTERY`, < 3.40 V); 0 unknown on external power (DECISION: the voltage under charge says little, and the core suspends its thresholds there, E2) |
| 9-11 | Charging Type | 0 (the charger does not report it) |
| 12-14 | Charging Fault | 0 |

Typical values: on the battery, good `00 C1 00`; low `00 41 01`; critical `00 C1 01`; USB charging `00 23 00`;
USB, charge complete `00 63 00`. Zephyr's BAS sends one notification (and one indication, if the central chose
indications) per `bt_bas_bls_set_*()` call; the adapter calls only the setters of changed fields, so a battery
state change is one update and plugging in USB three, the last carrying the final value. Zephyr reuses one static
`bt_gatt_indicate_params` for them; the value is copied at call time (`gatt.c` `gatt_indicate`) and no destroy
callback is set, so back-to-back updates are safe.

## "Pair me" (not implemented: product question, later package)

Advertising today runs only while the bridge is ACTIVE (`adv_policy.h`): two reed pulses within 10 s start it in the
fast mode (20 ms) for 30 s, then 1022.5 ms; after a disconnect during a ride it restarts in the fast mode with a
fresh 30 s window (B3). The AdvStart command is executed at once (`kick_adv(K_NO_WAIT)` → the system workqueue →
`bt_le_adv_start`), so a restart takes as long as one workqueue run (milliseconds, not measured). There is no
button gesture for it; a "pair me" affordance would be a new event into `AdvPolicy` that forces the fast window
(its private `settle(Fast, now, force=true)` already does exactly that).

## Hardware checks

What only the board and an Apple device can settle, each with its one-run check. The one run is the manual check of
`tools/hil/README.md` ("Manual Bluetooth check after flashing the bridge"), with the `ble_only-debug` image so the
USB console shows the log, and the expected lines listed there.

| # | Check | One-run check |
|---|---|---|
| H1 | TX Power Level is on air (A5) | `found` line: `"tx_power":0` |
| H2 | New DIS fields (G4) | `device_info` lines `serial` (16 hex digits, the same as the console's `ble: ready, … serial <S>`), `hardware` `xiao_ble/nrf52840`, `software` `NCS 3.4.2`; run twice across a reflash: the serial is unchanged |
| H3 | Battery Level Status (B1, B3) | `2BED` line read at connect: `"battery_present":true`, `"charge_state":"discharging_active"`, `"charge_level":"good"` on the battery (or `charging` / `"wired_power":"yes"` on USB). Plug or unplug USB during the run: a new `2BED` line, and no `2A19` line unless the percent changed |
| H4 | What the central grants (C12, X3) | console: `ble: link <n> params <i> x 1.25 ms, latency <l>, timeout <t>0 ms` about 5 s after connecting; with the Mac expect 72–96 (90–120 ms); repeat with the Watch in a workout |
| H5 | Data length before the MTU exchange (D1, D2) | console order: `ble: link <n> data length tx 69 rx 69 octets` before `ble: link <n> ATT MTU tx <x> rx <y>`. If the MTU line comes first, the controller does not start the update itself: record it (rule D2 then hangs on the central) |
| H6 | All three advertising channels, ADV_IND (A3, A4) | needs a sniffer (nRF Sniffer); `found` with `"connectable":true` shows ADV_IND only |
| H7 | Battery shown on the Watch or iPhone (report, "could not be verified") | after a ride: Watch Settings → Bluetooth → Health Devices → Xbike, and the iPhone Batteries widget; record what appears |
| H8 | DIS strings in Health (report) | Health → a cycling sample → Source/Device: does it show the serial, hardware, firmware and software strings? |
| H9 | Latency 4 (R6) | build with `CONFIG_BT_PERIPHERAL_PREF_LATENCY=4`, measure the current with a Watch connected, and repeat H4 and B3 (reconnect) |
