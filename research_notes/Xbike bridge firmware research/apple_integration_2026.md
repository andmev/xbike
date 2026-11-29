# Apple-first integration for the xbike bridge: what is legitimately possible (late 2026)

Researched 30 November 2026. Extends `ble_cycling_apple_watch.md` (29 Nov 2026) and does not repeat it.

Markers: **[V]** verified from the primary source named, read in this session (URL + section); **[S]** secondary
source or a primary source read only in part; **[U]** unverified, uncertain, or from memory; **[O]** opinion /
design judgement. **[T]** = settle with an on-device test.

Primary sources actually read this session:
- Apple, *Accessory Design Guidelines for Apple Devices*, **Release R32 Update 1, dated 2026-10-30** (408 pages),
  https://developer.apple.com/accessories/Accessory-Design-Guidelines.pdf — chapters 2, 3.7–3.8, 26–33, 45, 57
  read in full. (The previous note could not read the PDF; it was downloaded and text-extracted this time.)
- Apple, *Proximity-triggered pairing in the European Union*, https://developer.apple.com/proximity-pairing/
- Apple developer documentation (DocC JSON): AccessorySetupKit (framework page, "Discovering and configuring
  accessories", ASDiscoveryDescriptor, ASPickerDisplayItem, ASAccessorySession, SetupOptions, SupportOptions,
  Info.plist keys), Accessory Notifications, Accessory Live Activities, Accessory Transport Extension, Core NFC
  "Adding Support for Background Tag Reading", HealthKit HKDevice and the cycling quantity types, HIG Typography /
  Motion.
- Apple release notes (DocC JSON): iOS 26, 26.1–26.5, 27, 27.2; watchOS 26, 26.2, 26.4, 27.
- WWDC24 session 10203 "Meet AccessorySetupKit" (transcript), https://developer.apple.com/videos/play/wwdc2024/10203/
- Apple Support: "Go cycling with Apple Watch" (watchOS 27, 26 and 11 versions),
  https://support.apple.com/guide/watch/apd4cbc876c7/watchos ; Fitness+ "Customize your experience during a workout",
  https://support.apple.com/guide/fitness-plus/apd12f665e17 ; "Pair a third-party Bluetooth accessory"
  https://support.apple.com/en-us/105108
- Apple Developer account help "Developer account overview" (personal team limits),
  https://developer.apple.com/support/compare-memberships/ ; Apple "Requesting interoperability with iOS and iPadOS
  in the EU", https://developer.apple.com/support/ios-interoperability/ ; https://developer.apple.com/accessories/ ;
  https://developer.apple.com/find-my/ ; MFi https://mfi.apple.com/en/who-should-join and /en/faqs
- European Commission: press release IP/25/816 (19 Mar 2025) and the DMA page "Apple specification proceedings –
  Interoperability for connected devices", https://digital-markets-act.ec.europa.eu/developer-portal/interoperability/apple-specification-proceedings-interoperability-connected-devices-and-request-based-process_en
- Zephyr `main`: `subsys/bluetooth/services/bas/Kconfig.bas`, `include/zephyr/bluetooth/assigned_numbers.h`,
  `subsys/bluetooth/host/Kconfig`. Solomon Systech SSD1306 datasheet Rev 1.1 (Apr 2008).
- The project's own firmware (`firmware/app/prj.conf`, `ble_cycling_zephyr.cpp`, `gatt_tables.c`,
  `core/include/xbike/adv_policy.h`) — read to audit against the ADG.

Web search tools were unavailable for most of the session (usage limit; a DuckDuckGo bot challenge was not bypassed);
pages were fetched directly. Third-party reporting (DC Rainmaker, MacRumors, etc.) was therefore not re-checked.

---

## 1. The AirPods-style pairing card

**Answer: no, not for this device.** The AirPods card is Apple's private Proximity Pairing; the only third-party
equivalent is "proximity-triggered pairing", which Apple offers **only in the EU, only from iOS 26.5, only to
organisations** in the Apple Developer Program that sell the accessory under their brand, after self-certification
and registration with Apple's servers, and **only with an iOS companion app**. A hobby device with no paid
membership and no app does not qualify; imitating Apple's own advertisements is not legitimate and is out of scope.

- [V] Apple: "When an accessory in pairing mode is near an iPhone, the iPhone detects the accessory's Bluetooth LE
  advertisement and displays a pairing prompt." Available "in the European Union on iPhone with iOS 26.5 or later.
  To enable this feature, the accessory must complete self-certification and registration with Apple servers, and
  must have an iOS companion app." — https://developer.apple.com/proximity-pairing/ ("Availability and requirements")
- [V] To qualify the Account Holder must request access and you must: intend to develop and distribute or sell
  accessories "under your company's brand to customers in the European Union"; be "currently enrolled in the Apple
  Developer Program as an organization"; agree to the "Proximity-Triggered Pairing addendum" to the Program License
  Agreement. — same page.
- [V] The technical content (BLE advertising payload, connection modes, tests, self-certification) is in an
  "Accessory Proximity-Triggered Pairing Specification" available only after approval; for accessories that need a
  companion app, proximity pairing hands over to the in-app AccessorySetupKit flow. — same page ("Resources").
- [V] Legal origin: EU DMA Art. 6(7) specification decision DMA.100203 (19 Mar 2025) lists "Proximity-triggered
  pairing" among nine features; deadline "Beta version by the end of 2025. For end users by 1 June 2026." — EC DMA
  page (section "Implementation", "Timelines").
- [V] Apple lists it under "Accessory support in the European Union" (with stylus support for iPhone Duo, MagSafe
  case NFC chip, HCE NFC). — https://developer.apple.com/accessories/
- [V] Out-of-band pairing (ADG ch. 45) needs a wired transport and is specified in the MFi-only Accessory Interface
  Specification; App Launch (BLE) and App Match (BLE) prompts (ch. 28, 30) also point to the AIS. ADG 3.8: "Use of
  some features requires accessory developers to be a member of the program and to integrate specific MFi
  hardware." — ADG R32u1 ch. 3.8, 28, 30, 45.
- [V] MFi: "Individuals creating accessories for personal use" are listed under who does **not** need to join; only
  "Companies, organizations, government entities and educational institutions are eligible to apply". BLE-only
  accessories using Core Bluetooth or standard profiles do not need MFi. — https://mfi.apple.com/en/who-should-join ,
  https://mfi.apple.com/en/faqs
- [O] Closest legitimate substitute: (a) the AccessorySetupKit sheet with product image (§2) — needs an app, works
  worldwide; (b) the existing Watch flow (Settings → Bluetooth → Health Devices), polished by a clear advertised name,
  a fast-advertising window started by a button press, and a "PAIR ME / connected ✓" state on the OLED.

## 2. AccessorySetupKit (ASK)

What it shows
- [V] System picker "with images and names provided by the app"; one tap pairs the accessory to the app and grants
  Bluetooth (and Wi-Fi) access without the usual permission prompt. — https://developer.apple.com/documentation/accessorysetupkit (Overview); WWDC24 10203.
- [V] Image box 180 × 120 pt, transparent background, test light and dark; the picker also shows "the hardware name
  the accessory advertises over the air". — WWDC24 10203 transcript.
- [V] After setup the accessory appears in Settings → Privacy & Security → Accessories, and the accessory page is
  also reachable from Bluetooth settings, with product image, display name and hardware name; users can rename or
  remove it. — WWDC24 10203.
- [V] Platforms: iOS/iPadOS 18.0+. watchOS has no ASK, but "In watchOS 26 and later, if someone sets up an accessory
  with your iOS app by using AccessorySetupKit, a companion watchOS app can also use CoreBluetooth to communicate
  with the new accessory" (the watch app still shows TCC alerts). — ASK framework page ("Important"); "Discovering
  and configuring accessories" (last paragraph).

What the app needs
- [V] Info.plist `NSAccessorySetupKitSupports` = [`Bluetooth`], plus `NSAccessorySetupBluetoothServices`
  (16- or 128-bit UUID strings, SIG or custom), `NSAccessorySetupBluetoothNames`,
  `NSAccessorySetupBluetoothCompanyIdentifiers`; using an identifier not declared there crashes the app.
  — "Discovering and configuring accessories" ("Declare your app's accessories"); `NSAccessorySetupBluetoothServices`.
- [V] Each `ASDiscoveryDescriptor` needs `bluetoothServiceUUID` **or** `bluetoothCompanyIdentifier`, **and at least
  one** of: `bluetoothNameSubstring`; manufacturer data blob+mask (needs company ID); service data blob+mask (needs
  service UUID). Optional `bluetoothRange = .immediate`. — ASDiscoveryDescriptor (table); "Discovering…" (Display
  an accessory picker).
- [V] Setup options: `rename`, `confirmAuthorization`, `finishInApp`; support options `bluetoothPairingLE`,
  `bluetoothTransportBridging`, `bluetoothHID` (HID needs an extra custom service, iOS 18.4). — SetupOptions,
  SupportOptions, ASAccessorySession pages.
- [V] No entitlement or capability is mentioned in the ASK docs — only Info.plist keys. — pages above. [U] No source
  read states that ASK works under a free Personal Team; nothing read says it does not.
- [V] Free Apple Account in Xcode = "Personal Team": install on own device, max 3 devices, 3 apps per device,
  provisioning profiles "expire 7 days from issuance" (rebuild and reinstall weekly). TestFlight and App Store need
  the paid programme. — https://developer.apple.com/support/compare-memberships/ ("Enable a personal team in Xcode").

Fit for our peripheral
- [V]/[O] Works for a plain GATT peripheral: descriptor = service UUID 0x1818 (or 0x1816) + name substring "Xbike".
  The accessory needs **nothing new**: it already advertises both UUIDs and the complete name in the ADV PDU.
  No bonding needed (ASK pairs the accessory "with your app"; BLE pairing UI only if the accessory demands security).
- [O] Cost: an iPhone app that must be re-signed every 7 days without the paid programme. Benefit for xbike is
  modest: a nicer first-time sheet in the *iPhone* app, not in the Watch's Health Devices list (the Watch flow is
  separate and unchanged). Worth it only if a companion app is built for another reason (level history, settings,
  firmware update, diagnostics).

Status / battery afterwards
- [V] ASK itself exposes no battery field (ASAccessory has identifiers, displayName, descriptor, state). — ASAccessory.
- [V] ADG R32u1 ch. 33 (new, "supported starting in iOS 26.0, iPadOS 26.0, macOS 26.0, visionOS 26.0, and watchOS
  26.0"): accessories "may communicate battery status using the Battery Level and Battery Level Status
  characteristics defined in the Bluetooth Battery Service Specification – Version 1.1". Where the OS shows it is
  not stated in the ADG. [U]/[T] whether a Health Device connected only to the Watch shows its battery anywhere.
- [V] EU-only extras built on ASK: Accessory Transport Extension (iOS 26.2), Accessory Notifications (iOS 26.5),
  Accessory Live Activities (iOS 26.5) — "Customer installations … can only use the framework on devices located in
  the EU … signed in with an Apple Account with an EU country or region"; developers can test in any region.
  — framework pages (Overview, "Important"). [O] They forward notifications/Live Activities *to* an accessory; an
  OLED on an exercise bike gains little from that.

## 3. Apple Watch and Bluetooth cycling accessories (watchOS 10 → 27)

Already established in `ble_cycling_apple_watch.md`: CSC + CPS accepted, no bonding, crank data, Power Zones/FTP,
watchOS-only (not iOS), quirks (halved cadence, sticky watts in 2023 betas). New or re-verified:

- [V] Current (watchOS 27) wording unchanged: connect under Settings → Bluetooth → Health Devices; "Set Up Device"
  offers wheel size or crank length; it "automatically connects to your Apple Watch when you begin a cycling
  workout"; Power Zones "based on an estimate of your functional threshold power (FTP)—available after you connect
  … power meters, speed sensors, and cadence sensors"; 5–8 zones; needs date of birth, height, weight. — Apple
  Support "Go cycling with Apple Watch", watchOS 27.
- [V] **New relevance:** "When you start a cycling workout, it automatically shows up as a Live Activity on your
  iPhone. Tap it, and it will take over the entire display" — present in the watchOS 11, 26 and 27 versions of the
  page. So cadence/power from xbike already reach an iPhone screen with **no app**. — same page, intro.
- [V] HealthKit types fed by Watch-connected peripherals: `cyclingPower`, `cyclingCadence`, `cyclingSpeed` ("can be
  automatically collected by peripherals connected to an Apple Watch during cycling workouts"; samples "may be
  condensed and/or coalesced"); `cyclingFunctionalThresholdPower` ("the system automatically records estimated FTP
  samples on Apple Watch"). iOS 17 / watchOS 10+. — HealthKit docs for each identifier.
- [V] iOS 27 / watchOS 27: "HealthKit now supports heart rate and cycling power zones." — iOS 27 and watchOS 27
  release notes (HealthKit).
- [V] Heart-rate straps: watchOS 27 "When a third-party heart rate monitor is active, Apple Watch pauses background
  heart rate measurements and heart rate notifications … for the duration of the session." — watchOS 27 release
  notes. [O] Consequence: **do not expose Heart Rate Service (0x180D) from the grip-pulse board**; a bad grip
  signal would *replace* the Watch's optical HR in the workout and suppress HR alerts.
- [V] Fitness+ on-screen metrics: the guide mentions heart rate, calories, Burn Bar and rings from Apple Watch, and
  heart rate from "a Bluetooth enabled third-party heart rate monitor"; **no mention of cadence or power on screen**.
  The Watch page says accessories "automatically track metrics like cadence or power in Apple Fitness+ cycling
  workouts" (recorded, not necessarily displayed). — Fitness+ guide apd12f665e17; Watch cycling page (Note).
- [V] Devices in Health: `HKDevice` carries name, manufacturer, model, hardwareVersion, firmwareVersion,
  softwareVersion, localIdentifier, udiDeviceIdentifier. — HKDevice. [U] That the Watch fills these from the
  sensor's DIS strings (DC Rainmaker reported the sensor firmware version is recorded) — check in Health → sample →
  "Source/Device" after a ride [T]. This makes complete DIS strings user-visible.
- [U] FTMS (0x1826) support on the Watch: no Apple source found either way; no release note 26.x/27 mentions it.
  Keep CPS/CSC.
- [U] Whether Appearance, TX Power or BAS influence the Health Devices list or icon: no Apple source. [T].
- [V] Apple Watch-specific connection rules exist in the ADG (see §4, rule C10–C12).

## 4. Accessory Design Guidelines R32 Update 1 (2026-10-30), chapter 57 and 33 — audit list

Normative words (ADG ch. 2) [V]: **shall** = absolute requirement; **should** = "the full implications shall be
understood before choosing a different course"; **may** = optional. Quotes below are verbatim from the extracted
PDF text. "Device" = iPhone/iPad; watchOS devices named explicitly. Status = current firmware (`prj.conf`,
`ble_cycling_zephyr.cpp`, `gatt_tables.c`, `adv_policy.h`).

| # | ADG § | Rule (verbatim or exact numbers) | Level | Firmware today | Status |
|---|---|---|---|---|---|
| A1 | 57 | "shall support the Bluetooth 4.0 Specification or later" | shall | nRF52840, BT 5.x | OK |
| A2 | 57.1 | Peripheral or Broadcaster role | should | Peripheral | OK |
| A3 | 57.2 | advertise on all three channels 37, 38, 39 each event | should | Zephyr default | OK [U: not measured] |
| A4 | 57.3 | use ADV_IND / ADV_NOCONN_IND / ADV_SCAN_IND; "ADV_DIRECT_IND should not be used" | should | connectable legacy ADV_IND | OK |
| A5 | 57.4 | Advertising data should contain at least **Flags, TX Power Level, Local Name, Services** | should | Flags, UUIDs, Appearance, Name — **no TX Power Level** | **GAP** (+3 bytes: `BT_DATA_TX_POWER` 0x0A; 20/31 bytes used) |
| A6 | 57.4 | Local Name "should match the accessory's markings and packaging and not contain a colon ':' or semi-colon ';'" | should | "Xbike" | OK if the box is labelled "Xbike" |
| A7 | 57.4 | Name and TX Power "may" go in SCAN_RSP; "the device may not always perform active scanning" | may | name in both | OK (keep name in ADV, matches the Watch finding) |
| A8 | 57.4 | "primary services should always be advertised in the advertising PDU. Secondary services should not" | should | 0x1816, 0x1818 in ADV | OK |
| A9 | 57.4 | AD structures formatted length/type/data (Core Vol 3 Part C §18) | should | Zephyr | OK |
| A10 | 57.5 | "first use the recommended advertising interval of 20 ms for at least 30 seconds", then one of **152.5, 211.25, 318.75, 417.5, 546.25, 760, 852.5, 1022.5, 1285 ms** | should | 20 ms (32 u) for 30 s, then 1022.5 ms (1636 u) | OK |
| C1 | 57.6 | If both sides support the Connection Parameters Request procedure, "either shall use the procedure" | shall | Zephyr auto update (`BT_GAP_AUTO_UPDATE_CONN_PARAMS`) | OK [U: which procedure the SDC uses] |
| C2 | 57.6 | "The device will not read or use the parameters in the Peripheral Preferred Connection Parameters characteristic" | info | relies on active update request, not only PPCP | OK — the update request is what matters |
| C3 | 57.6 | Peripheral Latency ≤ 30 connection intervals | general | 0 | OK |
| C4 | 57.6 | **Supervision Timeout from 6 seconds to 18 seconds** | general | 6 s (600 × 10 ms) | OK, at the lower edge — **the old 2–6 s rule (QA1931) is superseded** |
| C5 | 57.6 | Interval Min ≥ 15 ms | general | 90 ms | OK |
| C6 | 57.6 | Interval Min ≤ 2 seconds | general | 90 ms | OK |
| C7 | 57.6 | Interval Min is a multiple of 15 ms | general | 90 ms | OK |
| C8 | 57.6 | One of: Interval Max ≥ Interval Min + 15 ms; or Max = Min = 15 ms | general | 105 − 90 = 15 | OK |
| C9 | 57.6 | Interval Max × (Latency + 1) ≤ 6 seconds | general | 105 ms | OK |
| C10 | 57.6 | Supervision Timeout > Interval Max × (Latency + 1) × 3 | general | 6 s > 315 ms | OK |
| C11 | 57.6 | **Apple Watch: Interval Min ≥ 30 ms and a multiple of 30 ms** | Watch | 90 ms | OK |
| C12 | 57.6 | **Apple Watch: Interval Max ≥ Interval Min + 30 ms, or Max = Min = 30 ms** | Watch | 105 − 90 = **15** | **VIOLATION** → request may be rejected by the Watch. Fix: 90–120 ms (`PREF_MIN_INT=72`, `PREF_MAX_INT=96`) |
| C13 | 57.6 | Note: Min = Max = 15 ms → "some devices (such as Apple Watch) will offer a 30 ms interval" | info | — | — |
| C14 | 57.6 | HID only: interval down to 11.25 ms may be accepted | info | no HID | n/a |
| D1 | 57.7 | "Accessories should support Data Packet Length Extension" (27 → 251 bytes) | should | not set explicitly; Zephyr `BT_AUTO_DATA_LEN_UPDATE` defaults y if `BT_DATA_LEN_UPDATE` | [U] check `.config`; low value for 5–8-byte payloads |
| D2 | 57.11 | Accessory supporting DLE "shall perform the packet length update procedure before performing the Exchange MTU Request handshake" | shall (if DLE) | the Watch/iPhone initiates MTU; peripheral does not | [U] check order if DLE is on |
| D3 | 57.11 | "An accessory operating as ATT server should select an MTU equal to or greater than the device's MTU request" | should | Zephyr default L2CAP MTU 23 → answers 23 | **deviation** (harmless for 8-byte notifications; fix costs RAM: `BT_L2CAP_TX_MTU`/`BT_BUF_ACL_RX_SIZE` ≈ 247) |
| P1 | 57.8 | "should be able to resolve a Resolvable Private Address in all situations"; devices use random addresses | should | no SMP, no IRK; never filters by peer address | n/a in practice (no accept list, no directed adv) — note as conscious deviation |
| P2 | 57.9 | "should not require special permissions, such as pairing, authentication, or encryption, to discover services and characteristics" | should | none required | OK |
| P3 | 57.10 | "should not request pairing until an ATT request is rejected using the Insufficient Authentication error code" | should | never pairs (`BT_SMP=n`) | OK |
| P4 | 57.10 | Once paired, "shall retain the distributed keys … If the pairing is no longer required, the accessory shall delete both sets of keys" | shall (if pairing) | no pairing | n/a |
| G1 | 57.12.1 | implement GAP Device Name; "The Device Name characteristic should be writeable" | should | read-only | **deviation** (acceptable: renaming conflicts with A6; Zephyr has `BT_DEVICE_NAME_DYNAMIC`) |
| G2 | 57.12.2 | "shall implement the Service Changed characteristic only if the accessory has the ability to change its services during its lifetime" | shall | Zephyr default includes it; firmware updates can change the GATT table | OK — keep it (DFU changes services) |
| G3 | 57.12.3 | "**The accessory shall implement the Device Information Service.** The service UUID … should not be advertised" | shall | own DIS table; not advertised | OK |
| G4 | 57.12.3 | DIS should support: Manufacturer Name (≤ 26 chars), Model Number (≤ 26 chars), **Hardware Revision, Firmware Revision, Software Revision, Serial Number** | should | Manufacturer "xbike", Model "XIAO nRF52840 bridge" (20), Firmware | **GAP: add Hardware Rev, Software Rev, Serial Number** (serial = FICR device ID, same source as the address) |
| G5 | 57.12.4 | iOS offers Battery, Current Time, ANCS to accessories; accessory "shall support Characteristic Value Indication of the Service Changed characteristic" when using them | shall (if used) | not used | n/a |
| G6 | 57.13 | HID over LE: "shall advertise the HID Service" | shall (if HID) | no HID | n/a |
| G7 | 57.14 | accessory "should minimize the use of ATT/GATT requests"; "should be robust enough to handle any error gracefully" | should | peripheral makes no client requests | OK |
| B1 | 33 | (iOS/watchOS 26+) battery via **Battery Level and Battery Level Status** (BAS 1.1) | may | BAS Battery Level only | **opportunity**: add Battery Level Status (Zephyr `CONFIG_BT_BAS_BLS`, verify it exists in NCS v3.4.2's Zephyr) |
| B2 | 33.1 | if BLS includes the optional Battery Level field, "shall send the same battery value as the Battery Level characteristic" | shall | — | apply when B1 is done |
| B3 | 33.1 | "shall only notify battery level change with Battery Level characteristic, and Power State change with Battery Level Status" | shall | — | apply when B1 is done (e.g. charging/USB power in BLS) |
| B4 | 33.2 | Characteristic Presentation Format descriptor only needed for multiple BAS instances | info | one BAS | OK |

Items not in the ADG at all [V by absence in ch. 57]: Appearance, advertising TX power value, maximum connections,
connection-less operation. Apple's older QA1931 rule "supervision timeout 2–6 s" no longer appears; it is now 6–18 s.

## 5. Other "feels native" features

| Feature | What it needs | For xbike |
|---|---|---|
| Battery in iOS Batteries widget / Bluetooth settings | [V] ADG ch. 32: classic HFP headsets via AT+XAPL / AT+IPHONEACCEV show a status-bar battery icon. ADG ch. 33: BLE BAS (Level + Level Status) supported from iOS/watchOS 26; display location unstated. [U] The Batteries widget for third-party BLE devices; [U] whether a sensor bonded to nothing and connected only to the Watch is shown anywhere. | Add BLS (cheap); test on Watch and iPhone [T]; do not promise it. |
| Find My network | [V] "enroll in the MFi Program to access the technical specifications" — https://developer.apple.com/find-my/ ; [V] MFi accepts only companies/organisations. | Out of reach. |
| Apple Home / Siri via Matter | [S] (from `matter_thread_apple_home.md`): a Matter-over-Thread device appears natively in Home with Siri and automations for supported device types; a test-VID device (0xFFF1) is added after an "Uncertified Accessory" sheet with "Add Anyway"; Home rejects unsupported device types; needs a Thread border router (HomePod mini / Apple TV 4K). No percent-free 1–16 control exists. | Parked (plan §11); unchanged. |
| Fitness+ on-screen metrics | [V] Guide lists HR/calories/Burn Bar/rings, plus third-party BT heart-rate monitors; cadence/power are tracked but not listed as on-screen. | Nothing to do; cadence/power are recorded. |
| iPhone Live Activity of the workout | [V] automatic for cycling workouts (watchOS 11+). | Already free; mention in README. |
| GymKit | [S] GymKit is an MFi "Fitness Equipment" technology (MFi home page lists "Fitness Equipment"); NFC tap + bidirectional data between Watch and gym machine. [V] MFi only for organisations; specs under NDA. | Out of reach (company, MFi licence, certified hardware). |
| HealthKit source naming | [V] HKDevice fields (name/manufacturer/model/hardware/firmware/software). [U] Watch copies DIS strings into HKDevice. | Complete DIS (G4); choose user-facing strings ("Xbike", "xbike project", model "Xbike Bridge", serial). |
| Live Activities / Dynamic Island of our own | [V] needs an iOS app (ActivityKit) [U: not re-read]; EU-only Accessory Live Activities go the other way (phone → accessory). | Not needed: the workout Live Activity exists. |
| NFC tag (XIAO NFC pads P0.09/P0.10, free in the pin map) | [V] iPhone XS+ reads NDEF tags in background "only when the user's iPhone is in use"; first URI record; universal link opens the app or **Safari if no app**; supported schemes include https, mailto, sms, tel, facetime, maps, `X-HM://` (HomeKit setup); "doesn't support custom URL schemes". — Core NFC "Adding Support for Background Tag Reading". [U] App Clip launch via NFC needs the paid programme + App Store. [U] Shortcuts personal automation "When NFC tag is scanned" can run user shortcuts without any app (could e.g. open the README or a Health view). [U] nRF52840 NFCT Type 2/4 tag emulation in NCS (`nfc_t2t`/`nfc_t4t` libraries) and the XIAO default `CONFIG_NFCT_PINS_AS_GPIOS`. | Small, cute, optional: tag opens the project's "how to pair / read the display" page; needs a coil antenna. |
| Proximity pairing, notification forwarding, Wi-Fi sharing (EU DMA) | [V] org membership + app (+ EU users). | Out of reach for a hobby build. |
| Interoperability request (DMA) | [V] needs an Apple Developer Program membership "in good standing". | Not useful here. |

## 6. On-device "Apple-like" experience on a 128 × 64 one-bit OLED (SSD1306) at 60–80 cm

Sources by analogy: Apple HIG Typography and Motion [V]; SSD1306 datasheet [V]. Everything else is [O].

Hard facts
- [V] HIG: watchOS default text 16 pt, minimum 12 pt; "avoid light font weights … prefer Regular, Medium, Semibold,
  or Bold"; SF has Rounded variants "to coordinate text with the appearance of soft or rounded UI elements".
  — HIG Typography ("Ensuring legibility", "Supporting Dynamic Type").
- [V] HIG Motion: "Add motion purposefully"; "Aim for brevity and precision in feedback animations"; "generally avoid
  adding motion to UI interactions that occur frequently"; "Let people cancel motion"; "Make motion optional … avoid
  using it as the only way to communicate important information". — HIG Motion ("Best practices", "Providing feedback").
- [V] SSD1306: 256-step contrast (0x81), frame frequency = Fosc / (D × K × mux), Fosc 333–407 kHz typical; built-in
  horizontal / diagonal scroll commands (0x26/0x27, 0x29/0x2A). — datasheet Rev 1.1, §8.3, 10.1.7, 10.2.1–10.2.2.
  [O] The panel refreshes at roughly 100 Hz; the bottleneck is the I2C transfer (1 KiB frame at 400 kHz ≈ 25 ms +
  overhead), so full-frame animation tops out near 30–40 fps; updating only changed 8-px pages is 2–8× faster.

Typography [O]
- Viewing distance 70 cm: a 40 px-tall digit on a 0.96" panel (≈ 0.17 mm pitch) is ≈ 6.8 mm, i.e. ≈ 33 arcmin —
  comfortable; 18 px ≈ 3 mm ≈ 15 arcmin — readable at a glance only with bold strokes; 8 px is "label" size only.
- Big level digits (40–48 px): rounded-geometric, monoline strokes **5–6 px** (≈ 1/8 of height), round terminals
  approximated by 1-px corner cuts, open apertures on 3/5/6/9 so they do not close up; flat-topped 4 and a 1 with a
  short flag and no foot (SF-like). Draw them as vector/hand-tuned bitmaps, not scaled-up 8×8 fonts.
- Secondary numbers (18–22 px): stroke 3 px, letter gap 2–3 px; **tabular (fixed-advance) figures** everywhere so
  values do not jitter; right-align numbers to a fixed column; units ("rpm", "W") in 8–10 px regular, baseline-aligned,
  never all-caps labels next to every value.
- Avoid inverse-video blocks except for a deliberate prompt (it lights most pixels: harsh and wears the panel).

Layout and restraint [O]
- One hero value (level) + two secondary (cadence, power) + a thin status row; 4–6 px outer margin, no boxes/frames
  around values; alignment and size carry the hierarchy, not lines.
- Words only for states that need action ("Set level", "Low battery"); sentence case; ≤ 12 characters.
- Status glyphs 8–10 px, single-weight 1-px or 2-px strokes, consistent optical size: Bluetooth rune (outline =
  advertising, solid = connected), battery outline with 4–5 fill steps (no percentage), small lightning when on USB.
  Show a glyph only when it carries information (e.g. hide the Bluetooth rune while connected and riding? — owner
  decision).

Motion [O] (each ≤ 300 ms, all skippable, never the only signal)
- Level change: the new digit slides 6–10 px from the direction of the change (up for "+") over 3–4 partial frames
  (≈ 120–160 ms) — directly tied to the press, which HIG endorses; holding the button disables the slide.
- Connection confirmation: Bluetooth rune grows 1 px and settles, or a single tick that draws on in ~200 ms, then
  the status text fades out by stepping contrast 0x81 down; avoid any blinking > 3 times.
- Wake/sleep: contrast ramp over ~200 ms (contrast steps cost 2 bytes each — nearly free) instead of a hard on/off.
- Not worthwhile: continuous animations, spinners while idle, hardware scroll marquees.

Burn-in care [O, plus plan §5 already shifts by 1 px/min]
- Keep static elements thin and dim; prefer contrast ≤ 0x7F while riding (also saves power); move the whole layout
  in a small orbit (±2 px) rather than a 1-px back-and-forth; turn off when idle (already planned); never leave an
  inverted prompt on screen longer than its timeout.

## 7. Ranked recommendation

| Rank | Item | Where | Effort | User-visible benefit | Risk |
|---|---|---|---|---|---|
| 1 | Fix the Apple Watch connection-parameter rule C12: request **90–120 ms** (Kconfig 72/96), latency 0, timeout 6 s (allowed 6–18 s) | firmware | S | fewer rejected updates → battery and link stability on the Watch | low; measure what the Watch grants (X3) |
| 2 | ADG advertising/GATT completeness: TX Power Level AD (A5); DIS Hardware Rev, Software Rev, Serial Number (G4) with user-facing strings; BAS **Battery Level Status** (B1–B3) for iOS/watchOS 26+ | firmware | S | correct source naming in Health, possible battery display on Apple devices, guideline conformance | low; BLS Kconfig must exist in NCS v3.4.2 [U] |
| 3 | OLED UX per §6: tabular rounded digits, a pairing/connected state, ≤ 300 ms level-change slide, contrast ramps, orbit shift | firmware | M | this *is* the "Apple-like" feel available without Apple | medium (I2C time must never delay cadence — keep display in its own low-priority thread) |
| 4 | "Pair me" mode: both-button press restarts the 20 ms / 30 s fast-advertising window and shows "Open Watch → Settings → Bluetooth" | firmware | S | makes Health Devices pairing feel guided | low |
| 5 | README/manual: Watch pairing steps, iPhone Live Activity, add Power/Cadence fields to the Indoor Cycle view, enter DOB/height/weight for Power Zones | docs | S | removes the most common "where are my watts" confusion | none |
| 6 | NFC tag → project how-to page (optional) | firmware + coil | S–M | tap phone to get instructions | low; needs antenna, pin config check |
| 7 | Companion iOS app with AccessorySetupKit (sheet with product image, level history, settings, diagnostics, firmware update) | app | L | nicer setup and settings; **does not** change the Watch path | medium: weekly re-signing without paid membership; maintenance |
| — | Do **not** expose Heart Rate Service from the grip board | firmware | — | protects the Watch's own HR and alerts | — |
| ✗ | AirPods-style card (proximity-triggered pairing), Find My, GymKit, MFi App Launch/App Match, EU notification forwarding | — | — | — | out of reach: organisation + paid programme (+ MFi, + EU, + app) |

## What could not be verified
- Whether Apple Watch or iPhone displays the battery of a BAS/BLS Health Device anywhere (ADG ch. 33 gives no UI).
- Whether the Watch copies DIS strings into HealthKit `HKDevice` for CSC/CPS sensors (only a 2023 secondary report).
- Whether AccessorySetupKit runs under a free Personal Team (no source either way; no entitlement is documented).
- Whether Appearance or TX Power affect the Watch's Health Devices list or icon.
- Whether NCS v3.4.2's Zephyr has `CONFIG_BT_BAS_BLS` (present on Zephyr `main`); which connection-update procedure
  the SoftDevice Controller uses; DLE/MTU defaults in the built `.config`.
- FTMS support on watchOS 26/27 (no Apple source found).
- Fitness+ on-screen cadence/power in late 2026 (Apple's guide does not list them).
- GymKit details (MFi NDA); Batteries-widget rules for third-party BLE devices; App Clip via NFC without a paid
  membership; Shortcuts NFC automation details.
- Third-party news coverage (DC Rainmaker, MacRumors) could not be re-checked: web search was unavailable and one
  engine showed a bot challenge, which was not bypassed.
