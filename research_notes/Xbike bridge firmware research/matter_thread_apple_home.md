# Matter over Thread on nRF52840 (nRF Connect SDK) with Apple Home, next to own BLE peripheral services

Research date: 29 November 2026. Convention: every bullet under "Cited Findings" was read on the linked page during this research (verified). Bullets under "Inferences" are reasoning or background knowledge that was NOT confirmed against a source in this session. "Gaps" list what needs an on-device experiment.

Overall caveat: Apple publishes almost nothing about how Home renders each Matter device type or how Siri parses numbers. Most of the device-type question could not be verified from sources and must be settled with a 1-evening experiment (flash each candidate endpoint, add to Home, try Siri and the Watch).

## 1. Device-type choice in Apple Home (render, Siri phrasing, exact 1–16)

### Takeaway
No source confirms any Apple-supported Matter device type that shows a bare integer 1–16. Every candidate Apple supports is percent (light, fan, blinds) or degrees (thermostat). The most promising route is a Dimmable Light (or Fan with SpeedMax=100) where "percent value == level" and firmware clamps to 16; whether Siri accepts "set Bike to 12" without the word "percent" and what it says back must be tested on device.

### Cited Findings
- Apple's official list (page dated 7 May 2026): the Home app supports Matter "air conditioners, bridges, lights, locks, outlets, switches, thermostats, blinds and shades, and sensors (motion, ambient light, contact, temperature, and humidity)". Mode Select, speakers, generic level/number devices are not on it. — [Apple Support 102135](https://support.apple.com/102135)
- Apple Home refuses unsupported device types outright: with a test-VID (0xFFF1) esp-matter device, declaring e.g. Water Valve (0x0042) or Soil Sensor makes Home report the device as not supported; changing only the device-type ID makes the same accessory work. So an unsupported type (e.g. Mode Select only) is likely to be rejected, not shown generically. — [Apple Developer Forums 844622](https://developer.apple.com/forums/thread/844622)
- iOS 27 (June 2026 beta report): Matter energy reporting added; Matter cameras, major appliances and new sensor types still unsupported. No new "number"-like type reported. — [Matter Alpha, 8 Jun 2026](https://www.matteralpha.com/industry-news/ios-27-apple-home-thread-1-4-4k-energy)
- Fan: a Matter fan with FanControl gets a percent control in Apple Home (poster's own confirmation "Looks like yes!", no Apple engineer reply). — [Apple Developer Forums 743900](https://developer.apple.com/forums/thread/743900)
- Fan: Home Assistant Matter PR text states Apple Home "always writes to PercentSetting" (not SpeedSetting) for fans. Secondary source, not Apple. — [home-assistant/core PR 169696 mirror](https://github-users.yhajoa.workers.dev/home-assistant/core/pull/169696)
- Fan spec math: speed = ceil(SpeedMax * percent * 0.01); percent = floor(speed / SpeedMax * 100). — [matter.js FanControl types](https://cdn.jsdelivr.net/npm/@matter/types@0.17.0/src/clusters/fan-control.d.ts)
- Fan sliders may be missing when the fan sits behind a Matter bridge (slider present when bound directly). — [Apple Developer Forums 805968](https://developer.apple.com/forums/thread/805968)
- Thermostat: HomeKit's default target-temperature range is 10–38 °C; values outside are clamped (openHAB HomeKit add-on doc). A Hubitat user reports HomeKit blocking setpoints below 10 °C, while a native Ecobee went to 7 °C, so the floor may be per-accessory. — [openHAB HomeKit add-on](https://v41.openhab.org/addons/integrations/homekit/); [Hubitat community](https://community.hubitat.com/t/homekit-integration-thermostat-can-t-be-set-to-less-than-10c/150489)
- Thermostat: Mysa states Matter platforms give a heat setpoint range of 7–30 °C for its device (device-specific). — [Mysa help](https://help.getmysa.com/articles/8694462671-matter-pairing-apple-home)
- Light: in Nordic's light-bulb sample logs, CurrentLevel is 254 at full and 1 at minimum; one thread reports Apple Home showing "1%–3%" after a physical button turned the light on (shows Home derives percent from CurrentLevel and that low levels display as small percents). — [DevZone 95509](https://devzone.nordicsemi.com/f/nordic-q-a/95509/multiple-issues-with-matter-light-bulb-sample-connecting-to-apple-homekit/407084)
- Apple's Siri-for-Home guide phrases brightness as "Set brightness to 55 percent". — [Apple Home User Guide, Siri](https://support.apple.com/en-us/guide/home/hmea998ed0c1/4.0/mac/10.15)
- Dimmer Switch (client-side LevelControl) and bindings are not supported by Apple Home; Generic Switch is, but only as scene triggers. — [DevZone 121589](https://devzone.nordicsemi.com/f/nordic-q-a/121589/seeking-workaround-for-dimmer-switch-control-via-level-cluster-in-apple-home)

### Inferences
- Dimmable Light, exact 1–16 %: if Apple maps percent p to level about p*254/100, adjacent percents are 2.54 levels apart, so firmware can decode any received level unambiguously with p = round(level*100/254) regardless of Apple's rounding direction. For write-back, set CurrentLevel = ceil(n*2.54) (12 -> 31, 16 -> 41); that value displays as n whether Apple floors or rounds. Values above 16 % must be clamped by firmware and written back as 16 (Home would then snap the slider back). Not verified: Apple's actual formula, and whether it honours MinLevel/MaxLevel (if it rescales MinLevel..MaxLevel to 0..100 %, set MaxLevel=254/MinLevel=1 and keep the defaults).
- Siri "set Bike to 12" on a light most likely means brightness 12 % (HomeKit Brightness is an integer percent 0–100 with step 1), and Siri's spoken/visual confirmation will say "12 %". The user's requirement (no percent phrasing when speaking) can probably be met; a UI that never shows "%" probably cannot. Background knowledge, unverified here.
- Fan with SpeedMax=16 is worse: Apple writes PercentSetting, so level 12 shows as floor(12/16*100)=75 %. Fan with SpeedMax=100 (speed == percent) behaves like the light option but adds FanMode Off/Low/Med/High semantics; no advantage unless Siri's fan grammar turns out better.
- Thermostat "set Bike to 12 degrees" would read naturally, but levels 1–9 are probably unreachable because of the ~10 °C HomeKit floor, and Fahrenheit-region devices would convert. An offset mapping (level+9) breaks the "12 means 12" rule. Likely unsuitable unless a test shows Home honours AbsMinHeatSetpointLimit = 1 °C.
- Window Covering = percent open/closed with inverted-sense confusion and "open/close" verbs; Speaker/volume and Mode Select are not in Apple's list, so expect rejection; Air Purifier is fan-based (percent). None gives a bare integer.
- Apple Watch: the Home app on watchOS shows the same slider for a light; Digital Crown changes it continuously. Nothing found on per-step haptic detents.
- If the "light" is turned Off in Home, firmware must decide: simplest is to ignore Off for resistance (keep last level) and immediately write OnOff back to On, or treat Off as "level 1". Home scenes like "Good night" (turn all lights off) will hit this device, so Off must be harmless. A fan or thermostat type avoids being swept up by "turn off the lights".

### Gaps (need on-device experiment)
- Whether Siri accepts "set Bike to 12" (no "percent") for light / fan / thermostat, and what each one replies.
- Apple's level<->percent formula and whether 1 % steps are reachable from the slider (slider granularity on iPhone/Watch) or only via Siri.
- Whether Home honours thermostat AbsMin/AbsMaxHeatSetpointLimit of 1–16 °C and shows whole degrees.
- Digital Crown haptics per step on Watch Ultra 2 / Series 10.
- No Apple-authored per-device-type/cluster table was found; developer.apple.com/apple-home/matter lists none. — [Apple: Matter support in iOS](https://developer.apple.com/apple-home/matter/)

## 2. Uncertified/development devices, onboarding, buttonless commissioning and reset

### Takeaway
A test-VID nRF device can be added to Apple Home as an uncertified accessory; NCS ships test DAC/PAI and default passcode/discriminator and can generate the QR and manual code at build time. Buttonless operation is feasible because BLE commissioning advertising can run from boot, but reset/re-pairing paths need to be designed in firmware.

### Cited Findings
- NCS defaults: VID 65521 (0xFFF1), PID 32774 (0x8006), discriminator 0xF00, passcode 20202021, SPAKE2+ iterations 1000; test DAC/PAI from `credentials/development/attestation/` used by default (`CONFIG_CHIP_FACTORY_DATA_USE_DEFAULT_CERTS`). — [NCS Matter add-on: factory provisioning](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/_sources/matter/end_product/factory_provisioning.rst.txt)
- `CONFIG_CHIP_FACTORY_DATA` is off by default; with it on, `SB_CONFIG_MATTER_ADD_ON_FACTORY_DATA_GENERATE` builds the data, `SB_CONFIG_MATTER_FACTORY_DATA_MERGE_WITH_FIRMWARE` flashes it with the app, `CONFIG_CHIP_FACTORY_DATA_GENERATE_ONBOARDING_CODES=y` emits manual code, QR text and a QR PNG. Needs a `factory_data` partition (multiple of 4 kB on nRF52). — same source
- Doc pitfalls: the `pm_static.yml` example offset (0xfb00) disagrees with the partition report (0xfb000) — verify; factory-data partition is not encrypted; Partition Manager is deprecated and planned for removal from main by end of 2026 (devicetree partitions instead). — same source
- Apple DTS on uncertified accessories: "by definition, an 'uncertified' accessory can do whatever it wants"; Apple gives no guarantees. Even a certified/DCL-listed OEM product can still show "Uncertified Accessory" in Home while commissioning succeeds. — [Apple Developer Forums 844646](https://developer.apple.com/forums/thread/844646)
- Commissioning BLE advertising lasts up to 15 minutes by default; Extended Announcement (`CONFIG_CHIP_BLE_EXT_ADVERTISING`) allows up to 48 hours; `CONFIG_CHIP_BLE_ADVERTISING_DURATION` sets minutes. — [NCS Matter add-on: low power](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/_sources/matter/getting_started/low_power_configuration.rst.txt)
- Factory reset options in NCS: shell `matter device factoryreset`; a factory-reset test event trigger (needs enable key in factory data); samples use a long button press. — [connectedhomeip nRF Connect CLI guide](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.4.0/matter/nrfconnect_examples_cli.html); [NCS test event triggers](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/latest/nrf/protocols/matter/end_product/test_event_triggers.html)
- A Kconfig `CONFIG_CHIP_LAST_FABRIC_REMOVED_ERASE_AND_REBOOT` exists (erase and reboot when the last fabric is removed); a DevZone thread reports it "Not Working" in one setup. — [DevZone 116237](https://devzone.nordicsemi.com/f/nordic-q-a/116237/config_chip_last_fabric_removed_erase_and_reboot-not-working/510891)
- Removing a Matter accessory can be done from Home or from iOS Settings > General > Matter Accessories ("Remove From All Services"). — [Apple Support 102135](https://support.apple.com/102135)
- iPhone on iOS 18+ can add Matter accessories without a hub; iPhone 15 Pro and later have a Thread radio. — [Apple Support 102135](https://support.apple.com/102135)

### Inferences
- With test VID Apple Home shows an "Uncertified Accessory" sheet with "Add Anyway"; no functional limits are known. No source found for an iOS 26/27 change (background knowledge, unverified).
- Manual pairing code for passcode 20202021 / discriminator 0xF00 is 34970112332 (standard SDK test value; from memory, not re-verified). The QR string depends on VID/PID, so take it from the build output.
- No-button flow: let CHIPoBLE advertising start automatically at boot while there is no fabric; because the window is 15 min (48 h with extended announcement), a power cycle (or waking from System OFF by pedalling) reopens it. Once commissioned, a new window is opened from Home ("Turn On Pairing Mode") over Thread.
- Buttonless factory reset candidates: (a) remove from Home -> last-fabric-removed erase+reboot (test that it fires; the device must be reachable when removed), (b) a write to a custom BLE characteristic, (c) a power-cycle pattern (e.g. N quick resets) counted in settings, (d) SWD/`nrfutil` erase during development.

### Gaps
- Exact iOS 26/27 wording/limits of the uncertified prompt; whether a hard-coded-test-value device (no factory data partition) and a factory-data device behave the same in Home — expected yes.
- Whether removal from Home reliably triggers the last-fabric action on a sleepy device that is asleep/off at that moment (likely not — the device then keeps a stale fabric and needs a local reset path).

## 3. Coexistence of custom BLE peripheral services with Matter in NCS

### Takeaway
Officially supported: Nordic documents adding custom BLE services to a Matter app via the BLE advertising arbiter, and the door-lock NUS variant is the reference. Radio is time-sliced with BLE always winning, so Thread loses frames; Nordic's guidance is to lengthen BLE intervals (example: 100 ms connection interval targets <10 % Thread retransmissions). No report of this exact product combination (Matter SED + always-connected CSC/CP peripheral to an Apple Watch) was found.

### Cited Findings
- The BLE Advertising Arbiter (Zephyr platform layer of the Matter SDK) queues advertising `Request`s by `priority` (lower number wins). Defaults: Matter commissioning = 0, DFU SMP = uint8 max. When the top request stops, the next one is started automatically; a higher-priority insert restarts advertising with its parameters. Request fields: `priority`, `options` (BT_LE_ADV_OPT_*), `minInterval`/`maxInterval` (0.625 ms units), `advertisingData`, `scanResponseData`, `onStarted`/`onStopped`; call `InsertRequest(request)`. Custom services must register with the arbiter. — [NCS Matter add-on: Adding Bluetooth LE services](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/_sources/matter/getting_started/adding_bt_services.rst.txt)
- That page gives no Kconfig list, no bonding guidance and no radio-coexistence numbers. — same source
- Door-lock NUS reference: uses the arbiter when multiple services share the default identity; requires pairing, commands accepted only at security level L2+. The door lock sample has moved out of the main SDK into the "nRF Door Lock and Access Control Add-on"; Matter docs themselves now live in an "ncs-matter" add-on. — [NUS service, door lock add-on](https://nrfconnectdocs.nordicsemi.com/addons/door_lock_and_access_control/latest/components/nus_service.html); [NCS lock sample page](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/samples/matter/lock/README.html)
- NCS 2.6 docs: the NUS extension was only offered for nRF52840 and nRF5340 DKs in the Matter-over-Thread variant (so nRF52840 + Thread + extra BLE service is a tested configuration). — [NCS 2.6 lock sample](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.6.0/nrf/samples/matter/lock/README.html)
- Dynamic multiprotocol: "Bluetooth Low Energy has always priority over 802.15.4"; Thread runs in MPSL timeslots; scheduling is automatic and not app-controllable; advice for SSED is to avoid BLE connection intervals that frequently overlap the CSL sync interval. — [DevZone 92102 (Nordic engineer, verified answer)](https://devzone.nordicsemi.com/f/nordic-q-a/92102/multiprotocol-device-acting-as-ble-peripheral-and-thread-ssed-at-the-same-time)
- NCS multiprotocol page: Thread/Zigbee is the side that loses packets (missed frames, missing MAC ACKs). Example parameters aimed at <10 % Thread retransmission with minimal data: connection interval 100 ms, event space 5.5 ms (scan 100/25 ms for centrals). Smallest timeslot 6.4 ms by default. Flash writes wait for a free timeslot and block Thread: blocking ≈ (smallest timeslot + flash write time) × number of flash operations — avoid long runs of small writes. More connections -> raise the connection interval. — [NCS: Multiprotocol support](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/protocols/multiprotocol/index.html)
- After commissioning the Matter stack logs "Fabric already commissioned. Disabling BLE advertisement" (CHIPoBLE advertising stops on its own). — [DevZone 121228](https://devzone.nordicsemi.com/f/nordic-q-a/121228/matter-case-resumption-delayed-10-minutes-on-nrf52840-due-to-ble-first-serial-fabric-fallback)
- Failure report (nRF54L15, NCS 3.0, custom NUS-like service used before commissioning): after the custom BLE connection, CHIPoBLE advertising failed to restart and the custom service restarted advertising by itself; commissioning worked only if the custom service had never been connected. Nordic pointed at missing start/stop state handling (`mIsStarted` in `NUSService::StopServer()`); thread unresolved. — [DevZone 123220](https://devzone.nordicsemi.com/f/nordic-q-a/123220/matter-ble-custom-service)

### Inferences
- The device can keep advertising its CSC/CP services while commissioned: once CHIPoBLE (priority 0) stops, the arbiter hands advertising to the custom request. While uncommissioned, the custom advertisement is pre-empted by Matter's unless the device supports multiple advertising sets; simplest is to accept that the Watch cannot find the bike during the pairing window.
- `CONFIG_BT_MAX_CONN` must be at least 2 if the Watch may be connected while the iPhone commissions over BLE (CHIPoBLE needs its own connection); the DevZone 123220 failure looks like exactly this kind of connection/advertising-slot contention. RAM per extra connection is small relative to 256 kB.
- CHIPoBLE adds its own GATT service (UUID 0xFFF6) to the same Zephyr GATT database; it does not remove or renumber application services, but the attribute table changes if services are registered dynamically — keep Service Changed / static registration so the Watch's GATT cache stays valid (background knowledge, unverified).
- CSC/CP at 1 notification/s is "minimal data", matching the assumptions of Nordic's 100 ms example. An Apple Watch chooses the interval; the peripheral can request a longer one (and peripheral latency) via connection parameter update. A SED (not SSED) only needs the radio for a data poll every few seconds plus retries, so collisions cost retries/energy rather than function; SSED/CSL is more collision-sensitive and is not needed here.
- Persisting the level to flash during a ride competes for timeslots (flash rule above): batch/defer writes.

### Gaps
- No measured data for Thread parent loss or packet loss with one BLE connection at 1 s notifications; no DevZone thread on Matter SED + connected sports-sensor peripheral was found. Needs a soak test (ride-length connection, count Thread parent changes/"No Response").
- What connection interval watchOS actually grants for CSC/CP and whether it accepts updates.
- Could not read the current NCS "Known issues" Matter entries (page too large for the tool); check KRKNWK items for the pinned NCS version by hand. — [NCS known issues](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/releases_and_maturity/known_issues.html)

## 4. Low power: ICD SIT vs LIT, polling, Apple support, behaviour when off

### Takeaway
Use SIT ICD (plain Thread SED) — Apple's LIT/check-in support is unconfirmed as of the newest sources. Command latency is bounded by the slow poll interval. The biggest risk for a device that powers down between rides is recovery time: reports show Apple hubs taking 10–18 minutes to re-establish CASE after an accessory reboot.

### Cited Findings
- Kconfig: `CONFIG_CHIP_ENABLE_ICD_SUPPORT`, `CONFIG_CHIP_ICD_IDLE_MODE_DURATION` (s; example 120), `CONFIG_CHIP_ICD_ACTIVE_MODE_DURATION` (ms; example 300), `CONFIG_CHIP_ICD_SLOW_POLL_INTERVAL` (ms; example 5000), `CONFIG_CHIP_ICD_FAST_POLLING_INTERVAL` (ms; example 200), `CONFIG_CHIP_ICD_ACTIVE_MODE_THRESHOLD`, `CONFIG_CHIP_ICD_REPORT_ON_ACTIVE_MODE` (off by default). SED needs `CONFIG_OPENTHREAD_MTD=y` and `CONFIG_OPENTHREAD_NORDIC_LIBRARY_MTD=y`. — [NCS Matter add-on: Reducing power consumption](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/_sources/matter/getting_started/low_power_configuration.rst.txt)
- SIT = slow poll ≤ 15 s; LIT > 15 s. LIT options: `CONFIG_CHIP_ICD_LIT_SUPPORT`, `CONFIG_CHIP_ICD_CHECK_IN_SUPPORT`, `CONFIG_CHIP_ICD_CLIENTS_PER_FABRIC`, `CONFIG_CHIP_ICD_UAT_SUPPORT`, `CONFIG_CHIP_ICD_SIT_SLOW_POLL_LIMIT`, `CONFIG_CHIP_ICD_DSLS_SUPPORT`. A LIT device runs as SIT until the first ICD client registers. — same source; [NCS 2.6 low power page](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.6.0/nrf/protocols/matter/getting_started/low_power_configuration.html)
- SSED: `CONFIG_CHIP_THREAD_SSED=y`, uses CSL; set slow and fast poll to the same value (example 500 ms). — same source
- Child timeouts (`CONFIG_OPENTHREAD_MLE_CHILD_TIMEOUT`, `..._CHILD_SUPERVISION_CHECK_TIMEOUT`, `..._CHILD_SUPERVISION_INTERVAL`) should exceed the slow poll interval. — same source
- Other savers: `CONFIG_LOG=n` and UART disabled in devicetree (serial keeps HFCLK on), `CONFIG_MATTER_LEDS=n`, `CONFIG_RAM_POWER_DOWN_LIBRARY=y`, `CONFIG_NRF_802154_TEMPERATURE_UPDATE_PERIOD` (default 60 s), `CONFIG_MPSL_CALIBRATION_PERIOD` (default 4 s, relevant with LFRC). — same source
- Known issue KRKNWK-16728: commercial ecosystems request short subscription intervals; a sleepy device accepts them by default and reports too often; workaround is to implement `OnSubscriptionRequested` and negotiate longer intervals. — [NCS known issues](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/releases_and_maturity/known_issues.html)
- Apple and LIT: Matter Alpha (4 Dec 2025) reported Apple and Google had finished ICD support internally but "no major ecosystems support this feature" yet, citing an unnamed source. The June 2026 iOS 27 beta write-up does not mention ICD/LIT. — [Matter Alpha, 4 Dec 2025](https://www.matteralpha.com/news/google-and-apple-are-ready-to-optimize-your-battery-powered-sensors); [Matter Alpha, 8 Jun 2026](https://www.matteralpha.com/industry-news/ios-27-apple-home-thread-1-4-4k-energy)
- Recovery after accessory reboot: nRF52840 DK (NCS 3.0.0 / 2.9.0, Apple TV border router) took 10+ minutes to respond in Home after reboot; the log shows CASE Sigma1 from the hub arriving ~1,095 s after boot. Poster says 2.9.1 worked and an EFR32MG24 recovered in under a minute; Nordic flagged it as a possible bug; unresolved. `CONFIG_CHIP_PERSISTENT_SUBSCRIPTIONS=y` helped only temporarily and the log still printed "Subscription persistence not supported". — [DevZone 121228](https://devzone.nordicsemi.com/f/nordic-q-a/121228/matter-case-resumption-delayed-10-minutes-on-nrf52840-due-to-ble-first-serial-fabric-fallback)
- Same pattern on Apple's forum (LIT ICD generic switch on ESP32-C6, nRF52840, EFR32MG24): device-side subscription resumption fails ("operational discovery failed: 32" after 45,000 ms), and the Apple TV starts a new CASE session ~10–15 minutes later. Apple DTS: the accessory could not find its previous controller; the 10–15 min looks like a hub-side discovery cycle; the accessory should advertise itself so controllers find it. Worse after a second border router (HomePod mini) was added. — [Apple Developer Forums 783080](https://developer.apple.com/forums/thread/783080)
- Power numbers: no official nRF52840 Matter-SED average-current figure found. Nordic points to the Online Power Profiler for Matter over Thread. A forum post mentions ~3.x µA sleep on an nRF52840 Matter-over-Thread product (anecdote). — [Nordic Academy: Online Power Profiler](https://academy.nordicsemi.com/courses/matter-fundamentals/lessons/lesson-4-power-optimization-in-matter/topic/online-power-profiler-for-matter-over-thread/); [DevZone 128246](https://devzone.nordicsemi.com/f/nordic-q-a/128246/how-to-reach-datasheet-level-2-9-a-system-on-idle-current-on-nrf54l15-dk-with-ncs-matter-sample)
- Apple's own recovery advice for Thread accessories: power off 5 minutes, power on, wait 10 minutes for the Thread network to stabilize. — [Apple Support 102056](https://support.apple.com/en-qa/102056)

### Inferences
- Worst-case latency of a Home command to a SED ≈ slow poll interval (+ retries); with 1–2 s slow poll while the bike is awake the knob feels near-instant; 5 s is Nordic's example. While a ride is in progress the BLE link already keeps the MCU waking every interval, so a 500–1000 ms Thread poll adds little.
- Design split: "awake" (riding / recently used) = SIT SED with short slow poll; "parked" = either stay attached with a long poll (≤15 s, SIT) or System OFF. System OFF makes Home show "No Response" after the subscription's max interval lapses, and after wake the hub may need minutes (10–18 min in the reports above) unless the device's own subscription resumption succeeds quickly. That delay would defeat "Hey Siri, set Bike to 12" right after getting on the bike, so staying attached as a slow-polling SED between rides is probably the safer default if the battery budget allows.
- A user-initiated command from Home/Siri may trigger an immediate fresh CASE attempt from the iPhone/hub (not waiting for the background cycle); unverified.
- Rejoin after wake uses stored Thread credentials and fabric keys from settings; no recommissioning is needed as long as the settings partition survives.

### Gaps
- Whether iOS/tvOS 26.x–27.x actually shipped LIT ICD check-in support (no primary Apple source either way).
- What subscription min/max intervals Apple hubs request from a SIT ICD and their energy cost; measure with PPK2.
- Real recovery time in Home after System OFF wake on the pinned NCS version with persistent subscriptions on, and whether a Siri command forces immediate reconnection.
- Average current of SED + connected BLE peripheral on the XIAO nRF52840 (board regulator/LED leakage included).

## 5. Attribute handling (persistence, server-initiated changes, startup)

### Takeaway
Little was verifiable from sources in this session; the points below are mostly SDK background knowledge and should be checked against the light_bulb sample of the pinned NCS version.

### Cited Findings
- Flash operations block Thread and wait for radio timeslots; many small writes add up: (smallest timeslot + write time) × count. — [NCS: Multiprotocol support](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/protocols/multiprotocol/index.html)
- In Nordic's light bulb sample, CurrentLevel spans 1..254 and Home reflects device-side changes (button press shown in Home, though as a surprising "1–3 %"). — [DevZone 95509](https://devzone.nordicsemi.com/f/nordic-q-a/95509/multiple-issues-with-matter-light-bulb-sample-connecting-to-apple-homekit/407084)
- A reported bug thread exists for the light_bulb sample on nRF52840 DK (details not fetched). — [DevZone 117762](https://devzone.nordicsemi.com/f/nordic-q-a/117762/bug-in-matter-light_bulb-example-on-nrf52840-development-board/517948)

### Inferences (background knowledge, verify in code)
- Server-side change: call `chip::app::Clusters::LevelControl::Attributes::CurrentLevel::Set(endpoint, value)` only in the Matter thread context — wrap in `chip::DeviceLayer::SystemLayer().ScheduleLambda([...]{ ... })` or hold `PlatformMgr().LockChipStack()`. The stack marks the attribute dirty and reports it to subscribers (subject to the subscription's min interval), so Home updates without polling.
- Incoming writes arrive via `MatterPostAttributeChangeCallback`; use that to forward the level to the bike logic. Guard against feedback loops when firmware writes back a corrected value.
- Persistence: mark CurrentLevel/OnOff as non-volatile in the ZAP file; NCS light bulb uses a deferred attribute persistence provider to avoid a flash write per slider step. With NVS/ZMS wear levelling on a multi-page settings partition, a few dozen writes per ride is negligible wear.
- Startup: StartUpCurrentLevel = null restores the previous level; StartUpOnOff should force On so the "light" never boots Off. Home sends MoveToLevelWithOnOff / On-Off commands; treat Off as a no-op and write OnOff back to true.

### Gaps
- Exact command Apple Home sends for a slider move vs Siri (MoveToLevel vs MoveToLevelWithOnOff, transition time) — capture with Matter logs.
- How fast Home shows a firmware-initiated correction (e.g. 20 % -> 16 %) and whether the slider visibly snaps back.

## 6. Thread network with Apple border routers

### Takeaway
Any current Apple hub is a border router; credentials are handled by iOS during commissioning. Multi-border-router homes and hub OS upgrades are the recurring source of instability reports.

### Cited Findings
- Thread border routers: Apple TV 4K, HomePod (2nd gen), HomePod mini, or compatible third-party; iPhone 15 Pro and later can control Thread accessories directly. — [Apple Support 102135](https://support.apple.com/102135)
- iOS supplies Wi-Fi/Thread credentials automatically during Matter pairing (apps don't prompt). — [Apple: Matter support in iOS](https://developer.apple.com/apple-home/matter/)
- Thread 1.4 "returned" in tvOS 27 developer beta 1; the ephemeral-code credential-sharing UI was not visible in iOS/tvOS 27 betas (June 2026); Apple reportedly recommends Matter 1.4.2-based implementations and OpenThread 1.4-certified accessories. — [Matter Alpha, 8 Jun 2026](https://www.matteralpha.com/industry-news/ios-27-apple-home-thread-1-4-4k-energy); [iphone-ticker.de on iOS 27](https://www.iphone-ticker.de/10-ios-27-zeigt-energieverbrauch-von-matter-steckdosen-an-279429/)
- User reports: Matter-over-Thread devices became unavailable after tvOS 26 upgrades, some needing re-pairing. — [Inovelli community](https://community.inovelli.com/t/tvos-26-broke-matter/20041)
- Multiple Apple border routers changing roles shift the Thread topology and cause dropouts when radio margin is thin; an Apple TV on Ethernet with a VPN broke Thread/Matter. — [HA community (IKEA ALPSUGA)](https://community.home-assistant.io/t/ikea-alpsuga-matter-thread-becomes-unavailable-frequently-long-case-timeout-loops/979203); [Apple Communities 256229978](https://discussions.apple.com/thread/256229978)

### Inferences
- SED reattach after wake with a stored dataset is typically seconds; when the border router reboots, the child must find a new parent after its child timeout / failed polls, then the Matter layer needs the hub to come back (minutes, per Apple's "wait 10 minutes" advice).
- 2.4 GHz: Thread channel is chosen by the Apple network; keep the bike's BLE and Thread antenna away from Wi-Fi routers; nothing bike-specific found.

### Gaps
- Typical join/rejoin times on Apple networks were not found in any source; measure.

## 7. Known failure modes and bugs

### Takeaway
The documented, relevant failures are slow reconnection after reboot with Apple hubs, CHIPoBLE/custom-BLE state conflicts, short subscription intervals on sleepy devices, and factory-data partition mistakes. Nothing was found on heap/stack exhaustion, watchdog or reboot loops specific to Matter + extra BLE.

### Cited Findings
- 10–18 min post-reboot unreachability on nRF52840 with Apple TV (NCS 2.9.0/3.0.0; 2.9.1 reportedly fine). — [DevZone 121228](https://devzone.nordicsemi.com/f/nordic-q-a/121228/matter-case-resumption-delayed-10-minutes-on-nrf52840-due-to-ble-first-serial-fabric-fallback)
- Subscription resumption failing with error 32 after 45 s; hub reconnects after 10–15 min. — [Apple Developer Forums 783080](https://developer.apple.com/forums/thread/783080)
- CHIPoBLE advertising fails to restart after a custom BLE service was connected (NCS 3.0, nRF54L15). — [DevZone 123220](https://devzone.nordicsemi.com/f/nordic-q-a/123220/matter-ble-custom-service)
- KRKNWK-16728 short subscription intervals on sleepy devices. — [NCS known issues](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/releases_and_maturity/known_issues.html)
- Commissioning failure after updating to NCS v3.1.0 reported on DevZone (details not fetched). — [DevZone 123856](https://devzone.nordicsemi.com/f/nordic-q-a/123856/matter-commissioning-failure-after-ncs-v3-1-0-update/546344)
- Custom nRF52840 boards (Adafruit Feather) failing to run Matter samples — board/partition porting issue thread (details not fetched). — [DevZone 103035](https://devzone.nordicsemi.com/f/nordic-q-a/103035/unable-to-get-matter-sample-running-on-the-adafruit-feather-nrf52840-express/443213)
- Factory data: partition offset typo in docs, must be page-aligned, unencrypted, test values must not ship. — [NCS factory provisioning](https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/_sources/matter/end_product/factory_provisioning.rst.txt)
- Home rejects unsupported device types entirely ("not supported"). — [Apple Developer Forums 844622](https://developer.apple.com/forums/thread/844622)

### Inferences
- 1 MB flash without OTA is comfortable: drop MCUboot/second slot and DFU-over-BLE (SMP), which also removes one arbiter client. The XIAO nRF52840's 2 MB QSPI flash is not needed; keep it suspended.
- XIAO ships with an Adafruit UF2 bootloader + SoftDevice region; NCS Matter expects the whole flash (or a custom `pm_static`/DT partition layout that preserves the bootloader). Settings partition should be several pages; fabric + Thread dataset + BLE bonds + app settings share it.
- Add the app's own stack/heap margin for the BLE host (bonding with the Watch uses settings and crypto); enable `CONFIG_CHIP_MALLOC_SYS_HEAP` watermarks during soak tests.

### Gaps
- No sourced reports on watchdog interaction, heap exhaustion or reboot loops for this combination; current Matter known-issues list not read.

## 8. Fallbacks if Matter does not fit or coexist

### Takeaway
No fallback removes the percent/degree limitation, because that comes from Apple Home's device types, not from where Matter runs. Splitting Matter onto the spare XIAO only solves radio/power coexistence, at the cost of a second always-on device and a BLE relay link.

### Cited Findings
- Apple Home supports Matter bridges as an accessory type. — [Apple Support 102135](https://support.apple.com/102135)
- Controls can be reduced behind a bridge (fan slider missing via bridge, present when direct). — [Apple Developer Forums 805968](https://developer.apple.com/forums/thread/805968)
- Nordic guidance for a Matter node talking to a BLE device exists as a DevZone thread on Matter-bridge-to-BLE (details not fetched). — [DevZone 94967](https://devzone.nordicsemi.com/f/nordic-q-a/94967/setting-matter-bridge-to-ble-device)

### Inferences
- Second XIAO as mains/USB-powered always-on Matter Thread device (could even be a router/FTD), relaying the level to the bike over BLE as a central: fixes "No Response" when the bike sleeps (Home always sees the relay; level is queued until the bike wakes) and removes Thread from the battery device. Costs: the bike then has two BLE links (Watch + relay) or the relay must connect only briefly; relay needs BLE central + Matter (heavier multiprotocol load per Nordic's scan guidance); stale-state handling when the bike is off. Expose it as a plain endpoint, not a "bridged node", to avoid the reduced-controls risk.
- HomeKit ADK over BLE: still an option technically for uncertified hobby devices (Home shows "uncertified"), gives the same HomeKit characteristic types (Brightness %, RotationSpeed %, TargetTemperature) so it does not solve the phrasing; the ADK is unmaintained and would be a second BLE GATT role on the same device; Apple hubs proxy BLE HomeKit accessories but with slow, connection-per-command latency. Not recommended.
- Siri Shortcuts + custom app: excluded by the user. A Home scene per level ("Hey Siri, Bike twelve" -> scene setting 12 %) is possible with no app: 16 scenes named by the user give exact, percent-free phrasing on iPhone/Watch/HomePod regardless of device type. This is the only percent-free voice path found that needs no experiment-dependent Siri parsing.

### Gaps
- Whether the bike-side BLE stack can hold Watch + relay connections with acceptable current; whether Home scenes named with numbers are recognised reliably by Siri ("Bike 12" vs "Bike twelve").
