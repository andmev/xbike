# Apple Watch as a BLE cycling collector (CSC 0x1816 + CPS 0x1818) and a Zephyr / nRF Connect SDK peripheral on nRF52840

Researched 29 November 2026. Labels: **[V]** = verified against the linked page in this session; **[I]** = inference; **[M]** = recalled from the specs/headers but NOT re-read in this session (treat as "verify before relying"); **[T]** = needs an on-device test.
Known-good baseline supplied by the project (not re-tested here): a Mac-emulated CSC sensor with Measurement flags 0x02, CSC Feature 0x0002, Sensor Location 0x06 (right crank), no bonding, was accepted by the Watch and saved average cadence.

Sources that could not be read: Apple's current Accessory Design Guidelines PDF (over the fetch size limit; values below come from Apple's older QA1931 note and a Silicon Labs page citing release R21), and the Stack Overflow mirror quoting the CSC profile formula (HTTP 401). The Bluetooth SIG CPS 1.1 and CSCS 1.0 HTML specs were read.

## 1. Which sensors Apple Watch supports, pairing, bonding, both services on one device, advertising, two Watches

### Takeaway
Apple Watch (watchOS 10 and later) pairs Bluetooth power meters, speed sensors and cadence sensors under Settings → Bluetooth → Health Devices and auto-connects them when a cycling workout starts; this is watchOS-only (not iOS, even in iOS 26). Nothing found documents Apple's rule for choosing between CPS crank data and CSC crank data when both exist, nor what the Watch requires in advertising — both must be tested on the device.

### Cited Findings
- [V] Apple names three accessory types: "power meters, speed sensors, and cadence sensors"; accessories add "cadence and power metrics to your cycling workout view". — [Apple, Go cycling with Apple Watch](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] Pairing steps: Settings on the Watch → Bluetooth → tap the sensor under Health Devices; under Set Up Device the Info button adjusts wheel size or crank length. — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] "After you've set up the accessory, it automatically connects to your Apple Watch when you begin a cycling workout." — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] The Apple page lists no model or minimum watchOS requirement. — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] The feature arrived with watchOS 10 (2023). — [DC Rainmaker, Apple Watch Power Meter Support](https://dcrainmaker.com/2023/07/meters-support-everything.html); [BikeRadar](https://bikeradar.com/news/apple-watch-os10-update)
- [V] Bluetooth only (no ANT+). "You cannot directly pair the Bluetooth FTMS signal at this time" (2023); trainers work only because they also broadcast the Cycling Power service. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Reader reports: a Schwinn IC4 (FTMS for power, plus a separate cadence-sensor service) showed cadence but no power on the Watch; a 2024 comment says FTMS indoor bikes still did not connect. — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html); [DC Rainmaker, Fitness+](https://dcrainmaker.com/2023/08/fitness-recording-workouts.html)
- [V] "Apple will pull in cadence values from the power meter signal (including on trainers)". The article states no preference rule between a power meter's cadence and a separate cadence sensor. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Several power meters, heart-rate sensors and cadence/speed sensors can be saved in the list. A search summary of the5krunner says the Watch "will only use one of each type"; another summary says two sensors at a time. These conflict and neither page was read in full. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html); [the5krunner](https://the5krunner.com/2023/06/09/watchos-10-how-to-pair-bike-sensors-cadence-speed-power/)
- [V] Apple Frameworks Engineer (2025): "Cycling sensors connectivity to iOS is not supported in iOS 26. It's only supported on watchOS." — [Apple Developer Forums 793399](https://developer.apple.com/forums/thread/793399)
- [V] Same thread, the asker's observation: on Apple Watch, standard BLE Cycling Power and CSC sensors "do connect automatically and their data is written to HealthKit". — [Apple Developer Forums 793399](https://developer.apple.com/forums/thread/793399)
- [V] Neither SIG service imposes security: every characteristic has Security Permissions "None", meaning the service "does not impose any requirements". — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html); [CSCS 1.0](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CSCS_v1.0/out/en/index-en.html)
- [V] A commenter notes a sensor already connected to another central could not be paired elsewhere ("I've often had to unpair devices to get them paired elsewhere"). — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)

### Inferences
- [I] Bonding/encryption is not required: the specs require none and the project's unbonded CSC baseline worked. Declare all characteristics with plain read/write permissions (no `_ENCRYPT`), so the Watch never gets an Insufficient Authentication error that would start pairing.
- [I] One peripheral exposing both 0x1816 and 0x1818 is what most real power meters and trainers do (IC4 and trainer reports above show multi-service devices listing fine), so it should be accepted. Which cadence source wins is unknown. The safest design is to make both services report the SAME crank counter and event time, so the choice does not matter; the cheaper alternative is to expose CPS only (with Crank Revolution Data) once power works, since Apple is documented to take cadence from the power meter signal.
- [I] Put both 16-bit service UUIDs (0x1816, 0x1818) in the advertising packet, as the Zephyr CSC sample does for CSC. Apple's Health Devices list almost certainly filters on advertised service UUIDs, because a scanning central cannot know services otherwise without connecting.
- [I] Two Watches at once: BLE allows it only if the peripheral supports two simultaneous connections and keeps advertising after the first connects (`CONFIG_BT_MAX_CONN=2`). Nothing in Apple's material forbids it; the "single master" comment above describes ordinary one-connection sensors.

### Gaps
- [T] Whether the Watch lists a device that advertises both UUIDs, and whether it shows one entry or two roles.
- [T] Which service supplies cadence when both carry crank data; whether cadence is double-counted or duplicated in Health.
- [T] Whether Appearance (0x0484 power sensor, 0x0483 cadence sensor [M]) affects listing or the icon. No source found.
- [T] Whether the Watch initiates pairing/bonding on its own, and whether it tolerates a peripheral that requests security.
- No source states the exact model list; watchOS 26 runs on Series 6 and later [M], so Ultra 2 and Series 10 are covered either way.
- No reliable source on the maximum number of simultaneously connected sensors per type.

## 2. What the Watch does with power and cadence; Fitness+; calories; omitting power

### Takeaway
Power and cadence appear in the Workout views, feed Power Zones and an FTP estimate, and are stored in Health per second; in Fitness+ they are recorded but, per the latest reports found (2024), not shown on the Fitness+ screen. There is no spec value for "power unknown", and an early report says the Watch kept the last power value when updates stopped — so send explicit 0 W, or do not expose CPS at all until power is trustworthy.

### Cited Findings
- [V] "Compatible Bluetooth accessories you connect to your Apple Watch automatically track metrics like cadence or power in Apple Fitness+ cycling workouts." — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] August 2023: during a Fitness+ workout the data was shown neither on the Watch nor on the Fitness+ screen; it appears afterwards in the workout record and in Apple Health. Reader comments from 2024: the Watch now shows power and cadence during Fitness+ sessions, but "There's still no way to see it on the Fitness+ screen." — [DC Rainmaker, Fitness+](https://dcrainmaker.com/2023/08/fitness-recording-workouts.html)
- [V] Power Zones "are based on an estimate of your functional threshold power (FTP)", shown in "five to eight segments"; manual FTP under Settings → Workout → Cycling Power → Custom; zones are computed only if date of birth, height and weight are entered. — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] FTP estimation needs a power meter plus heart rate and "at least 5 sessions of 10 minutes in length"; Apple says it updates about every 30 days. Custom zones are not overridden. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Power and cadence fields must be added to the Indoor Cycle workout view or "you won't see the power during the ride". — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Storage: per-second samples in Health under Cycling Power / cadence; the sensor's firmware version is recorded; left/right balance is not stored. "Apple actually can write up to two values per second, unconsolidated". — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Third-party code note: "HKLiveWorkoutDataSource collects them by default on watchOS 10+" (cyclingPower, cyclingCadence). — [moblin PR 436](https://github.com/eerimoq/moblin/pull/436)
- [V] Crank length is settable for meters that support it; wheel size is set at pairing. A commenter hit a lower limit on wheel circumference (reported as 300 mm, later described as "below 900"). — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos); [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Calories: no Apple documentation found. Two users report the Watch overestimates by about 30% against power-based figures and "seems to completely ignore the power meter input". Anecdotal, 2023–2024. — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] "Sticky watts" (2023 beta): "when you stop pedaling, but the power values continue to be recorded". — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Another user saw "values with 0 watts show up regularly in Apple Health" with a Zwift Hub; so 0 W samples are stored as real samples. — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] CPS: the Measurement is notified when "a power-related measurement is available"; Instantaneous Power is a mandatory field; the spec defines no "not available" value for it (0xFFFF "Not Available" exists only in the offset-compensation response). — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] A user on watchOS 26.2 reported cadence, distance and average watts missing from the Fitness summary after a workout (gym-equipment thread, anecdotal). — [Apple Community 256215241](https://origin-discussions2-us-dr-prz.apple.com/thread/256215241)

### Inferences
- [I] There is no spec-compliant "power unknown". Options: (a) keep notifying CP Measurement with 0 W (stored as real zeros, lowers average power, affects FTP data); (b) stop notifying CP Measurement while still notifying CSC Measurement (spec-legal, since CPS notifies only when a measurement is available, but the sticky-watts report suggests the Watch may hold the last value for some time); (c) do not expose 0x1818 in firmware builds/modes where power is not trustworthy. For a bike whose power is modelled from knob level, (c) at build/mode level plus (a) when the crank is stopped is the least surprising.
- [I] When the crank is stopped, send 0 W explicitly rather than going silent, to avoid sticky watts.
- [I] Active Energy most likely does not use sensor power; do not expect calorie numbers to change when CPS is added.

### Gaps
- [T] How long the Watch holds the last power value after CP Measurement notifications stop while the link stays up; whether it then shows "--" or 0.
- [T] Whether Active Energy changes with power present (compare two identical rides).
- [T] Whether Fitness+ on Apple TV/iPhone/iPad in late 2026 shows cadence or power on screen. No source newer than 2024 comments found.
- [T] Whether a CPS-only device (no CSC) triggers the wheel-size prompt, and whether a CPS device without Wheel Revolution Data avoids speed/distance being taken from the sensor.
- Apple's exact HealthKit documentation for `HKQuantityTypeIdentifierCyclingPower` / `CyclingCadence` / `CyclingFunctionalThresholdPower` was not read; identifiers are [M] (iOS 17 / watchOS 10).

## 3. Bluetooth SIG service definitions

### Takeaway
CPS needs three characteristics (Measurement notify, Feature read, Sensor Location read) and no Control Point as long as wheel data, multiple locations and configurable settings are not offered; CSCS needs only Measurement and Feature. Crank data in both is a uint16 revolution counter that rolls over plus a uint16 event time in 1/1024 s that rolls over every 64 s; notify about once per second.

### Cited Findings
- [V] CPS characteristics: Cycling Power Feature (M, Read), Cycling Power Measurement (M, Notify; Broadcast optional), Sensor Location (M, Read), Cycling Power Control Point (O, Write + Indicate), Cycling Power Vector (O, Notify). — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] Control Point becomes mandatory "if the Server supports Wheel Revolution Data", and for multiple sensor locations, configurable settings, offset compensation or client parameter requests. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] "The Server should notify this characteristic at a regular interval, typically once per second while in a connection"; not client-configurable. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] CP Measurement flags (uint16): b0 Pedal Power Balance Present, b1 Balance Reference, b2 Accumulated Torque Present, b3 Torque Source, b4 Wheel Revolution Data Present, b5 Crank Revolution Data Present, b6 Extreme Force Magnitudes, b7 Extreme Torque Magnitudes, b8 Extreme Angles, b9 Top Dead Spot Angle, b10 Bottom Dead Spot Angle, b11 Accumulated Energy Present, b12 Offset Compensation Indicator. Field order: Flags, Instantaneous Power, then optional fields in flag order. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] Instantaneous Power is sint16 in watts; Crank Revolution Data is a 4-byte struct present when bit 5 is set. — [trouble-host characteristic docs](https://docs.embassy.dev/trouble-host/0.2.3/default/prelude/characteristic/constant.CYCLING_POWER_MEASUREMENT.html)
- [V] CPS crank event time: 1/1024 s, "rolls over every 64 seconds"; cumulative crank revolutions: "intended to roll over and is not configurable". CPS wheel event time is 1/2048 s (rolls over every 32 s) — different from CSC's 1/1024 s. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] "the Server should ignore the extra crank revolutions that may be detected when the user is not pedaling"; "Average cadence is not accurate unless 0 cadence events (i.e., coasting) are subtracted." — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] Cycling Power Feature: bits 0–21 defined, static for device lifetime; bit 16 Sensor Measurement Context (0 force-based, 1 torque-based); Distributed System Support field (01 = not for use in a distributed system); reserved bits 0. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] CSCS characteristics: CSC Measurement (M, Notify, CCCD mandatory), CSC Feature (M, Read), Sensor Location ("Mandatory if the Multiple Sensor Locations feature is supported, otherwise optional"), SC Control Point ("Mandatory if at least one SC Control Point procedure is supported, otherwise excluded"). — [CSCS 1.0](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CSCS_v1.0/out/en/index-en.html)
- [V] CSC Measurement: flags uint8, b0 wheel data present, b1 crank data present; wheel = uint32 revolutions + uint16 time (1/1024 s, 64 s rollover, count "not permitted to roll over"); crank = uint16 revolutions (rolls over) + uint16 time (1/1024 s, 64 s rollover). Notified about once per second, interval set by the server. — [CSCS 1.0](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CSCS_v1.0/out/en/index-en.html)
- [V] CSC Feature bits: b0 Wheel Revolution Data Supported, b1 Crank Revolution Data Supported, b2 Multiple Sensor Locations Supported. Feature 0x0002 = crank only. — [CSCS 1.0](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CSCS_v1.0/out/en/index-en.html)
- [V] The CSCS spec defines no special payload for "no motion". — [CSCS 1.0](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CSCS_v1.0/out/en/index-en.html)
- [V] Sensor Location enum (shared): 0 other, 4 front wheel, 5 left crank, 6 right crank, 7 left pedal, 8 right pedal, 9 front hub, 10 rear dropout, 11 chainstay, 12 rear wheel, 13 rear hub. — [Zephyr peripheral_csc sample](https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/samples/bluetooth/peripheral_csc/src/main.c)
- [V] Collector cadence = change in cumulative crank revolutions divided by change in last crank event time between two measurements, allowing for rollover (search summary of a Stack Overflow answer quoting the CSC profile; page itself not readable). — [Stack Overflow mirror](https://kiwix.lema.org/stackoverflow.com_en_all_2023-11/questions/64624472/ble-cycling-speed-and-cadence-service-crank-timing-data)
- [V] A reset of counters to zero while stopped caused a large spike in a collector (anecdote from the same thread summary). — [Stack Overflow mirror](https://kiwix.lema.org/stackoverflow.com_en_all_2023-11/questions/64624472/ble-cycling-speed-and-cadence-service-crank-timing-data)

### Inferences
- [I] Minimal CPS payload for this project: flags 0x0020 (crank data only) → 8 bytes: `20 00 | power lo hi | crank revs lo hi | event time lo hi`. Fits the default 23-byte ATT MTU (20-byte payload). Feature: bit 3 "Crank Revolution Data Supported" set [M: bit numbering not re-read] → 0x00000008, 4 bytes little-endian. Sensor Location 1 byte.
- [I] Minimal CSC payload (matches the known-good baseline): `02 | crank revs lo hi | event time lo hi` = 5 bytes; Feature `02 00`.
- [I] Stopped crank: keep notifying at 1 Hz with the counter and the event time unchanged. Delta revolutions = 0 → the collector derives 0 rpm. Never advance the event time without a new revolution, and never reset the counters during a connection (spike risk). All arithmetic on deltas must be modulo 65536 on both fields.
- [I] Event time must be the time of the last actual crank event, not the notify time; if cadence is synthesised from another source (e.g. the bike's own rpm), integrate fractional revolutions and stamp the event time at the interpolated instant of the last whole revolution, otherwise 1 Hz quantisation produces cadence jitter (e.g. alternating 1 and 2 revolutions per packet).
- [I] Collector zero-timeout values (how long Apple Watch, Garmin or Zwift keep the last cadence when packets repeat or stop) were not found in any source; typical head units drop to zero after roughly 2–4 s of unchanged data [M, unverified].

### Gaps
- Exact octet sizes/resolutions of the other optional CPS fields (balance uint8 in 1/2 %, torque uint16 in 1/32 Nm, energy uint16 kJ) are [M]; irrelevant if only bit 5 is used.
- Exact Cycling Power Feature bit index for "Crank Revolution Data Supported" must be read from the spec table before coding.
- [T] Apple Watch's cadence timeout and its behaviour on counter reset after a sensor reboot.

## 4. Connection behaviour: Apple's BLE accessory rules, reconnection

### Takeaway
Apple's published numbers: advertise at 20 ms for at least 30 s, then one of nine exact longer intervals; connection-parameter requests must satisfy a set of formulae or are rejected. No source documents how the Watch scans for a known sensor that reappears mid-workout — this is the largest on-device test item.

### Cited Findings
- [V] "First, advertise at 20 ms intervals for at least 30 seconds"; then "152.5 ms, 211.25 ms, 318.75 ms, 417.5 ms, 546.25 ms, 760 ms, 852.5 ms, 1022.5 ms, 1285 ms"; "These specific intervals are the ones to be used exactly!" — [Apple QA1931](https://developer.apple.com/library/archive/qa/qa1931/_index.html)
- [V] Connection parameter rules: Interval Min ≥ 15 ms (multiples of 15 ms); Interval Min + 15 ms ≤ Interval Max (Max == 15 ms allowed); Interval Max × (Latency + 1) ≤ 2 s; Interval Max × (Latency + 1) × 3 < supervision timeout; Latency ≤ 30; 2 s ≤ supervision timeout ≤ 6 s. — [Apple QA1931](https://developer.apple.com/library/archive/qa/qa1931/_index.html)
- [V] "If an accessory requests Interval Min == Interval Max == 15 ms, some Apple devices will scale the interval to 30 ms". — [Apple QA1931](https://developer.apple.com/library/archive/qa/qa1931/_index.html)
- [V] The current home of these rules is section "49.6 Connection Parameters" of Accessory Design Guidelines for Apple Devices; R21 (2023-10-12) was the latest release when that page was written; minimum interval 15 ms. — [Silicon Labs](https://docs.silabs.com/bluetooth/8.3.0/mobile-apps-suitable-connection-parameters)
- [V] A blog excerpt of ADG R17 gives a shorter rule set: latency up to 30, supervision timeout 2–6 s, Interval Min at least 15 ms; request "may be rejected" otherwise. Rule wording differs between releases. — [cnblogs R17 excerpt](https://cnblogs.com/crz2014/p/16466509.html)
- [V] Apple: the accessory "automatically connects to your Apple Watch when you begin a cycling workout". — [Apple](https://support.apple.com/guide/watch/apd4cbc876c7/watchos)
- [V] Reports: the user is "not notified if your sensors have connected" at ride start (search summary); a sensor must be awake (shake / spin cranks) to appear in the pairing list. — [DC Rainmaker search summary](https://dcrainmaker.com/2023/07/meters-support-everything.html); [the5krunner](https://the5krunner.com/2023/06/09/watchos-10-how-to-pair-bike-sensors-cadence-speed-power/)

### Inferences
- [I] Safe request for a 1 Hz sensor: Interval Min 30 ms, Max 45 or 60 ms, latency 0–4, timeout 4–6 s; e.g. 45–60 ms, latency 4, timeout 6 s satisfies 60 × 5 = 300 ms ≤ 2 s and 900 ms < 6 s. Zephyr: `CONFIG_BT_PERIPHERAL_PREF_MIN_INT=24`, `MAX_INT=40..48` (1.25 ms units), `PREF_LATENCY`, `PREF_TIMEOUT=400..600` (10 ms units) [M: symbol names].
- [I] Advertise 20 ms for 30 s after boot/wake/disconnect, then fall back to 152.5 ms (244 × 0.625 ms) or 318.75 ms (510 × 0.625 ms). In Zephyr this needs custom `BT_LE_ADV_PARAM` with min = max = the exact value; the stock `BT_LE_ADV_CONN_FAST_1` (30–60 ms) and `FAST_2` (100–150 ms) presets [M] are not on Apple's list.
- [I] Since the Watch connects "when you begin a cycling workout", it must scan or issue a pending connection for known sensors while a workout is active. A sensor that wakes mid-workout and advertises fast will probably be picked up, but latency and persistence are undocumented.
- [I] Default ATT MTU (23) is enough for both payloads; no MTU or data-length negotiation is needed by the peripheral.

### Gaps
- [T] Reconnect after the sensor sleeps and wakes mid-workout: time to reconnect at 20 ms vs 152.5 ms advertising; whether the Watch keeps trying for the whole workout or gives up.
- [T] Whether the sensor may start advertising after the workout has started (first connection of the session).
- [T] Whether the Watch holds the connection outside workouts, or disconnects at workout end (affects sleep policy and battery budget).
- [T] The connection interval the Watch actually picks and whether it accepts parameter update requests (log `le_param_updated`).
- The current ADG release number and any Watch-specific notes were not read (PDF too large to fetch). Read chapter "Bluetooth Low Energy" manually at https://developer.apple.com/accessories/Accessory-Design-Guidelines.pdf.

## 5. Zephyr / nRF Connect SDK implementation

### Takeaway
Zephyr ships a CSC sample (`samples/bluetooth/peripheral_csc`) that hand-declares the service with `BT_GATT_SERVICE_DEFINE`; no ready-made CSC or CPS library and no CPS sample were found, so both services are declared by hand. Since Zephyr 4.0 the host no longer restarts advertising for you: restart it from the `recycled` connection callback.

### Cited Findings
- [V] The sample defines the service with `BT_GATT_SERVICE_DEFINE(csc_svc, ...)` on `BT_UUID_CSC`: CSC Measurement (NOTIFY, CCC callback), Sensor Location (READ), CSC Feature (READ), SC Control Point (WRITE + INDICATE with its own CCC). It advertises flags + 16-bit UUIDs for CSC and BAS, name in scan response, with `bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ...)`. — [Zephyr peripheral_csc main.c](https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/samples/bluetooth/peripheral_csc/src/main.c); [sample README](https://docs.zephyrproject.org/latest/samples/bluetooth/peripheral_csc/README.html)
- [V] The sample notifies with `bt_gatt_notify(NULL, &csc_svc.attrs[1], buf, sizeof(buf))` once per second from the main loop, gated by a single global flag set in the CCC callback; battery via `bt_bas_set_battery_level()`. It does not restart advertising after disconnect. — [Zephyr peripheral_csc main.c](https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/samples/bluetooth/peripheral_csc/src/main.c)
- [V] The same sample is carried in the NCS docs tree. — [NCS docs](https://nrfconnectdocs.nordicsemi.com/ncs/latest/zephyr/samples/bluetooth/peripheral_csc/README.html)
- [V] A search for a Zephyr/NCS Cycling Power service or sample (`BT_CPS`, `bt_cscs`) found nothing; NCS has an RSCS (running) sample only. — [NCS peripheral_rscs](https://developer.nordicsemi.com/nRF_Connect_SDK/doc-legacy/2.8.0/nrf/samples/bluetooth/peripheral_rscs/README.html)
- [V] `bt_gatt_notify`: with `conn == NULL` it notifies "all peer that have notification enabled via CCC"; `attr` may be the characteristic declaration or the value attribute; returns 0 or a negative errno. — [Zephyr GATT server API](https://docs.zephyrproject.org/latest/doxygen/html/group__bt__gatt__server.html)
- [V] `bt_gatt_notify_cb` called from the system workqueue returns an error instead of waiting for resources. `bt_gatt_is_subscribed(conn, attr, BT_GATT_CCC_NOTIFY)` checks one connection. `bt_gatt_notify_multiple` does not support `conn == NULL` and needs peer support. — [Zephyr GATT server API](https://docs.zephyrproject.org/latest/doxygen/html/group__bt__gatt__server.html)
- [V] `bt_gatt_notify(NULL, ...)` returns -ENOTCONN (-128) when nobody is connected/subscribed; developers commonly treat it as non-fatal. — [Nordic DevZone 81958](https://devzone.nordicsemi.com/f/nordic-q-a/81958/bt_gatt_notify-returning--enotconn)
- [V] Zephyr 4.0 migration guide: automatic advertiser resumption is deprecated; deprecated `BT_LE_ADV_OPT_CONNECTABLE`, `BT_LE_ADV_OPT_ONE_TIME`, `BT_LE_ADV_CONN`; new `BT_LE_ADV_OPT_CONN`, `BT_LE_ADV_CONN_FAST_1`, `BT_LE_ADV_CONN_FAST_2`. "the application has to take over the responsibility of restarting the advertiser. Refer to the extended advertising sample". — [Zephyr migration guide 4.0](https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/doc/releases/migration-guide-4.0.rst)
- [V] Later commits removed the transitional symbols and internal resume code entirely. — [Zephyr commit, remove _BT_LE_ADV_OPT_ONE_TIME](https://pigweed.googlesource.com/third_party/github/zephyrproject-rtos/zephyr/+/5762ff5b5860f279d7f6f1a79301d48f824bdb7c)
- [V] Reference restart pattern: `BT_CONN_CB_DEFINE` with `.recycled`; the recycled callback only raises an event, and a thread restarts advertising (`bt_le_ext_adv_start(adv, BT_LE_EXT_ADV_START_DEFAULT)`). Restart happens after the connection object is freed, not in `disconnected`. — [Zephyr extended_adv advertiser sample](https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/samples/bluetooth/extended_adv/advertiser/src/main.c)
- [V] A DevZone user got -ENOMEM (-12) restarting advertising after switching from `BT_LE_ADV_CONN` to FAST_1/FAST_2 in a central+peripheral app (search summary; resolution not read). — [Nordic DevZone 124501](https://devzone.nordicsemi.com/f/nordic-q-a/124501/advertiser-can-t-restart-unless-deprecated-macro-bt_le_adv_conn-is-used-central-peripheral-are-both-active)
- [V] Identity: the nRF FICR DEVICEADDR is factory-programmed and usable as the identity address; `bt_id_get()` is the portable way to read it; with `CONFIG_BT_SETTINGS` the identity is only available after `settings_load()` ("No ID address. App must call settings_load()"). — [Nordic DevZone 110610](https://devzone.nordicsemi.com/f/nordic-q-a/110610/nrf5340-read-ficr-deviceaddr-and-set-ble-mac-random-address/484735); [Nordic DevZone 65025](https://devzone.nordicsemi.com/f/nordic-q-a/65025/how-to-set-static-nrf52-mac-address-in-using-nrf-connect-sdk/273523)
- [V] A DevZone thread is titled "BLE address no longer matches FICR->DEVICEADDR in NCS v3.x" (content not read). — [Nordic DevZone 125667](https://devzone.nordicsemi.com/f/nordic-q-a/125667/ble-address-no-longer-matches-ficr--deviceaddr-in-ncs-v3-x)

### Inferences
- [I] Declare two static services with `BT_GATT_SERVICE_DEFINE` (UUID constants `BT_UUID_CSC`, `BT_UUID_CSC_MEASUREMENT`, `BT_UUID_CSC_FEATURE`, `BT_UUID_SENSOR_LOCATION`, `BT_UUID_CPS`, `BT_UUID_CPS_MEASUREMENT`, `BT_UUID_CPS_FEATURE` exist in `zephyr/bluetooth/uuid.h` [M]). Omit SC Control Point and CP Control Point: with crank-only data and a single location they are "excluded"/optional by spec, and the baseline without them worked. Avoid indexing `attrs[n]` by hand where possible; prefer `bt_gatt_find_by_uuid(svc.attrs, svc.attr_count, uuid)` once at init.
- [I] Notify from a `k_work_delayable` on a dedicated workqueue or a thread at 1 Hz, not from the BT RX context. Per connection: `bt_conn_foreach` + `bt_gatt_is_subscribed` + `bt_gatt_notify(conn, ...)`, or simply `bt_gatt_notify(NULL, ...)` and ignore -ENOTCONN. On -ENOMEM (no buffers; e.g. link stalled) drop the sample — the next packet carries cumulative counters, so nothing is lost. Never block or retry in a loop.
- [I] Kconfig sketch: `CONFIG_BT=y`, `CONFIG_BT_PERIPHERAL=y`, `CONFIG_BT_DEVICE_NAME`, `CONFIG_BT_DEVICE_APPEARANCE=1156` (0x0484) [M], `CONFIG_BT_BAS=y`, `CONFIG_BT_DIS=y` with manufacturer/model/firmware revision strings (the Watch records sensor firmware version, per DC Rainmaker), `CONFIG_BT_MAX_CONN=2` if two centrals are wanted, `CONFIG_BT_SMP=n` or no encrypted attributes to keep pairing out of the picture, `CONFIG_BT_PRIVACY=n`.
- [I] Address stability: the Watch can only recognise an unbonded sensor by its address (it has no IRK without bonding), so the peripheral must advertise with a fixed identity address — never an RPA (`CONFIG_BT_PRIVACY=n`). On nRF52 the default static random identity derives from FICR and survives reboot and reflash [M]; given the NCS 3.x thread above, log `bt_id_get()` across a power cycle and a full erase to confirm, and if it changes, create the identity explicitly with `bt_id_create()` from FICR before `bt_enable()`/after `settings_load()` as the docs require.
- [I] For a second simultaneous central, restart advertising in `connected` (when free connection slots remain) as well as in `recycled`. Legacy advertising with `bt_le_adv_start` is enough; extended advertising brings no benefit for a 31-byte payload and older scanners may not see it.
- [I] Advertising payload budget (31 bytes): flags (3) + 16-bit UUID list 0x1816, 0x1818 (6) + appearance (4) + shortened name; put the complete name and Battery/DIS UUIDs in the scan response.

### Gaps
- Zephyr GAP docs page moved; exact preset intervals, `bt_id_create` rules and `bt_le_adv_start` error list were not re-read ([M] items above).
- Which Zephyr version the target NCS release bundles (and therefore whether `BT_LE_ADV_CONN` still compiles) must be checked in the project's west manifest.
- [T] Whether the Watch reads DIS/BAS and shows battery level anywhere.

## 6. Known issues and community reports

### Takeaway
Reported problems cluster around FTMS-only equipment (unsupported), speed-sensor data being ignored or wrong, sensors held by another central, and early-beta bugs (halved cadence, sticky watts); no report found says the Watch needs a Control Point or any Apple-specific characteristic.

### Cited Findings
- [V] 2023 beta: "All cadence values are halved (e.g., 90RPM becomes 45RPM)". — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] 2023 beta: sticky watts after pedalling stops; Apple can write two unconsolidated values per second. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] watchOS 10: a paired speed sensor's data was not used while "cadence sensor works fine" (forum thread title/summary). — [Apple Developer Forums 736037](https://developer.apple.com/forums/thread/736037); [MacRumors](https://forums.macrumors.com/threads/speed-sensor-useless-in-watch-os-10.2403391)
- [V] Elite trainers: power shown but speed/distance missing or absurd (≈190 km/h) because of wheel-circumference limits. — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] Devices showing cadence but not power: Schwinn IC4 (power only via FTMS), Stages SB20, Specialized Turbo Levo (suspected: iPhone holding the connection). — [DC Rainmaker comments](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] A DC Rainmaker commenter: the Watch auto-connects but "sometimes disconnects it immediately when i go to check what is paired" (search summary). — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)
- [V] watchOS 26.2: user report of cadence, distance and average watts missing from the Fitness summary (gym equipment context). — [Apple Community 256215241](https://origin-discussions2-us-dr-prz.apple.com/thread/256215241)
- [V] A third-party app developer notes "a power meter that sends no crank data would keep cadence at 0" in their own merge logic — a reminder that consumers of Health data may prefer the power meter's cadence even when it is absent. — [moblin PR 436](https://github.com/eerimoq/moblin/pull/436)
- [V] CPS: Control Point optional unless specific features are offered; the client is expected to configure it for indications only if present. — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)

### Inferences
- [I] No evidence that the Watch requires the CP Control Point or a vendor characteristic: the unbonded, control-point-free CSC baseline worked, and Control Point is optional by spec. DC Rainmaker notes the Watch can trigger calibration on meters that support it, which implies it uses the Control Point only when present.
- [I] Do not expose Wheel Revolution Data (in either service) unless speed is wanted: it makes the CP Control Point mandatory by spec, triggers the wheel-size prompt, and speed is the most bug-ridden path in the reports.
- [I] The halved-cadence report is a warning for dual-source devices: test cadence against a metronome with CPS-only, CSC-only and both.
- [I] Keep the device connected to only one central at a time unless `CONFIG_BT_MAX_CONN` ≥ 2 and advertising continues; an iPhone app (or the Mac used for debugging) holding the only connection makes the sensor invisible to the Watch.

### Gaps
- No watchOS 11 / watchOS 26-specific reports about reconnect failures or "Not Connected" for third-party power meters were found; absence of reports is not evidence of absence.
- Whether the halved-cadence and sticky-watts bugs were fixed in release builds was not confirmed.

## 7. Power arithmetic on the sensor side

### Takeaway
Instantaneous Power is a signed 16-bit integer in watts; the spec leaves smoothing to the sensor. No authoritative source on vendor smoothing windows was found in this session.

### Cited Findings
- [V] Instantaneous Power: sint16, unit watt. — [trouble-host characteristic docs](https://docs.embassy.dev/trouble-host/0.2.3/default/prelude/characteristic/constant.CYCLING_POWER_MEASUREMENT.html)
- [V] Notify "typically once per second"; the Measurement is sent when "a power-related measurement is available". — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] Accumulated Energy (optional, bit 11) starts at 0 kJ and "is not expected to roll over". — [CPS 1.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CPS_v1.1/out/en/index-en.html)
- [V] Apple stores per-second power samples and may store two per second. — [DC Rainmaker](https://dcrainmaker.com/2023/07/meters-support-everything.html)

### Inferences
- [I] Send one value per second that is the mean power over the last second (or over the last completed crank revolution, which is what crank-based meters do [M]); leave 3 s / 10 s smoothing to the display. Clamp to 0…32767 and round to the nearest watt.
- [I] At zero cadence send 0 W with unchanged crank counter/time; head units generally show 0 W / 0 rpm after their own timeout [M].
- [I] For power modelled from a lookup (knob level × cadence), a small low-pass (about 1–2 s) on cadence before the lookup avoids 1 Hz quantisation noise in power; keep total energy unbiased (average of smoothed power ≈ average of raw).
- [I] Notify at exactly 1 Hz, not faster, to avoid the "two values per second" duplication noted above.

### Gaps
- Typical vendor smoothing (per-revolution vs fixed 1 s) and head-unit zero-cadence timeouts: no source read; Garmin/Wahoo/Zwift developer documentation was not reached within the tool budget.

## On-device test list (Ultra 2 and Series 10, current watchOS)
1. Listing: advertise 0x1816 + 0x1818 with and without Appearance; note what Health Devices shows and what setup prompts appear (wheel size, crank length).
2. Cadence source with both services; metronome check for halved/doubled cadence in CPS-only, CSC-only, both.
3. Power gap: stop CP Measurement for 10 s while CSC continues — displayed value and Health samples; compare with sending 0 W.
4. Stopped crank with repeated counters: time until the Watch shows 0 rpm.
5. Sleep/wake mid-workout: reconnect time at 20 ms and at 152.5 ms advertising; sensor first advertising only after workout start.
6. Sensor reboot mid-workout (counters reset to 0): spike or not.
7. Does the Watch stay connected outside a workout; does it pair/bond; which connection interval it sets; does it accept a parameter update.
8. Address stability across power cycle, reflash and full erase; Watch still recognises the sensor.
9. Two Watches connected at once with `CONFIG_BT_MAX_CONN=2`.
10. Active Energy with and without power; Fitness+ on-screen metrics; Health entries (Cycling Power, Cycling Cadence, FTP estimate after 5 rides).
