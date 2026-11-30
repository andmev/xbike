#pragma once
// Battery Level Status (0x2BED, Bluetooth Battery Service 1.1) of the bridge: what the core's
// SetBatteryStatus means in the characteristic's Power State field (Apple ADG R32u1 ch. 33;
// docs/apple-ble-compliance.md rows B1-B3).
//
// Pure, no Zephyr includes: unit-tested on the host (firmware/app/tests/host/test_battery_status.cpp).
// The adapter passes the fields to Zephyr's BAS (CONFIG_BT_BAS_BLS, bt_bas_bls_set_*) and
// static_asserts that these enum values equal Zephyr's.
//
// Value on air (what Zephyr's bas_bls.c sends with no optional field enabled): 3 bytes
//   [0]    Flags = 0x00: no Identifier, no Battery Level, no Additional Status
//   [1..2] Power State, uint16 little-endian:
//          bit 0     Battery Present                          0 no, 1 yes
//          bits 1-2  Wired External Power Source Connected    0 no, 1 yes, 2 unknown
//          bits 3-4  Wireless External Power Source Connected 0 no (always: there is none)
//          bits 5-6  Battery Charge State   0 unknown, 1 charging, 2 discharging active, 3 discharging inactive
//          bits 7-8  Battery Charge Level   0 unknown, 1 good, 2 low, 3 critical
//          bits 9-11 Charging Type          0 unknown or not charging (the charger does not say)
//          bits 12-14 Charging Fault Reason 0 none known
// DECISION: the optional Battery Level field is NOT included. Zephyr's bt_bas_set_battery_level()
// also notifies Battery Level Status when that field is enabled, which ADG 33.1 forbids ("shall
// only notify battery level change with Battery Level characteristic"); without the field rule B2
// (same value in both) cannot be broken either.
#include <array>
#include <cstddef>
#include <cstdint>

#include <xbike/battery.h>

namespace xbike::app::ble {

enum class BlsWired : std::uint8_t { No = 0, Yes = 1, Unknown = 2 };
enum class BlsChargeState : std::uint8_t {
    Unknown = 0,
    Charging = 1,
    DischargingActive = 2,    // running from the battery
    DischargingInactive = 3,  // on external power, the charger idle (full)
};
enum class BlsChargeLevel : std::uint8_t { Unknown = 0, Good = 1, Low = 2, Critical = 3 };

struct BlsPowerState {
    bool battery_present = false;
    BlsWired wired = BlsWired::No;
    BlsChargeState charge_state = BlsChargeState::Unknown;
    BlsChargeLevel charge_level = BlsChargeLevel::Unknown;
};

constexpr bool operator==(const BlsPowerState &a, const BlsPowerState &b)
{
    return a.battery_present == b.battery_present && a.wired == b.wired &&
           a.charge_state == b.charge_state && a.charge_level == b.charge_level;
}
constexpr bool operator!=(const BlsPowerState &a, const BlsPowerState &b) { return !(a == b); }

// The power state for the core's facts.
//  - Battery present: always yes. DECISION: the product runs from its LiPo cell; the firmware
//    cannot tell a missing cell from a full one (the charger holds the pin at ~4.2 V), so it never
//    claims "no battery".
//  - Wired power: USB (or the charger's status, which implies it).
//  - Charge state: charging; on USB with the charger idle = discharging inactive; else active.
//  - Charge level from the core's battery state: OK good, WARNING low, NO_FLASH_WRITES and
//    LOW_BATTERY critical. DECISION: unknown while on external power, because the voltage under
//    charge says little about the charge and the core suspends its thresholds there (E2).
constexpr BlsPowerState bls_power_state(bool external_power, bool charging, BatteryState state)
{
    BlsPowerState p{};
    p.battery_present = true;
    p.wired = external_power || charging ? BlsWired::Yes : BlsWired::No;
    if (charging) {
        p.charge_state = BlsChargeState::Charging;
    } else if (external_power) {
        p.charge_state = BlsChargeState::DischargingInactive;
    } else {
        p.charge_state = BlsChargeState::DischargingActive;
    }
    if (external_power || charging) {
        p.charge_level = BlsChargeLevel::Unknown;
    } else if (state == BatteryState::OK) {
        p.charge_level = BlsChargeLevel::Good;
    } else if (state == BatteryState::WARNING) {
        p.charge_level = BlsChargeLevel::Low;
    } else {
        p.charge_level = BlsChargeLevel::Critical;
    }
    return p;
}

constexpr std::uint16_t encode_power_state(const BlsPowerState &p)
{
    return static_cast<std::uint16_t>((p.battery_present ? 1u : 0u) |
                      (static_cast<unsigned>(p.wired) & 0x3u) << 1 |
                      (static_cast<unsigned>(p.charge_state) & 0x3u) << 5 |
                      (static_cast<unsigned>(p.charge_level) & 0x3u) << 7);
}

constexpr std::size_t kBlsValueSize = 3;

// The characteristic value as Zephyr sends it (flags 0, power state little-endian).
constexpr std::array<std::uint8_t, kBlsValueSize> encode_bls_value(const BlsPowerState &p)
{
    const std::uint16_t ps = encode_power_state(p);
    return {0x00, static_cast<std::uint8_t>(ps & 0xFF), static_cast<std::uint8_t>(ps >> 8)};
}

// Which fields differ: Zephyr's BAS sends one notification (and indication) per bt_bas_bls_set_*()
// call, so the adapter calls only the setters of the changed fields.
enum BlsField : std::uint8_t {
    kBlsPresent = 1u << 0,
    kBlsWired = 1u << 1,
    kBlsChargeState = 1u << 2,
    kBlsChargeLevel = 1u << 3,
};

constexpr std::uint8_t changed_fields(const BlsPowerState &from, const BlsPowerState &to)
{
    std::uint8_t m = 0;
    if (from.battery_present != to.battery_present) {
        m |= kBlsPresent;
    }
    if (from.wired != to.wired) {
        m |= kBlsWired;
    }
    if (from.charge_state != to.charge_state) {
        m |= kBlsChargeState;
    }
    if (from.charge_level != to.charge_level) {
        m |= kBlsChargeLevel;
    }
    return m;
}

// What Zephyr's BAS holds before the first set (bt_bas_bls_init: power state 0).
constexpr BlsPowerState kBlsInitial{};

// The order in which the adapter calls the setters of the changed fields. Each call notifies and
// may wait for a buffer, so a central's read can land between two calls and see an intermediate
// value; the order keeps every intermediate value plausible:
//  - external power appears:    wired first, then charge state, then charge level (the charger
//                               only charges once the cable is there);
//  - external power disappears: charge state and charge level first, then wired (no "charging"
//                               while the cable is already reported gone);
//  - otherwise:                 charge state, then charge level.
// Battery Present goes first when it becomes true and last when it becomes false.
struct BlsSetOrder {
    std::array<BlsField, 4> fields{};
    std::size_t count = 0;
};

constexpr BlsSetOrder bls_set_order(const BlsPowerState &from, const BlsPowerState &to)
{
    const std::uint8_t changed = changed_fields(from, to);
    BlsSetOrder o{};
    auto add = [&o, changed](BlsField f) {
        if ((changed & f) != 0) {
            o.fields[o.count++] = f;
        }
    };
    const bool power_gone = from.wired == BlsWired::Yes && to.wired != BlsWired::Yes;
    if (to.battery_present) {
        add(kBlsPresent);
    }
    if (!power_gone) {
        add(kBlsWired);
    }
    add(kBlsChargeState);
    add(kBlsChargeLevel);
    if (power_gone) {
        add(kBlsWired);
    }
    if (!to.battery_present) {
        add(kBlsPresent);
    }
    return o;
}

} // namespace xbike::app::ble
