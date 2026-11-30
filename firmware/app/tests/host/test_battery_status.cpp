// Battery Level Status power state from the core's SetBatteryStatus: ble/battery_status.h
// (audit rows B1-B3).
#include <cstdint>
#include <vector>

#include "battery_status.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;
using xbike::BatteryState;

TEST_CASE("battery_status: on the battery, the charge level follows the core's state")
{
    const BatteryState states[] = {BatteryState::OK, BatteryState::WARNING,
                       BatteryState::NO_FLASH_WRITES, BatteryState::LOW_BATTERY};
    const BlsChargeLevel want[] = {BlsChargeLevel::Good, BlsChargeLevel::Low,
                       BlsChargeLevel::Critical, BlsChargeLevel::Critical};
    for (int i = 0; i < 4; ++i) {
        const BlsPowerState p = bls_power_state(false, false, states[i]);
        CHECK(p.battery_present);
        CHECK(p.wired == BlsWired::No);
        CHECK(p.charge_state == BlsChargeState::DischargingActive);
        CHECK(p.charge_level == want[i]);
    }
}

TEST_CASE("battery_status: on USB, charging or idle; the level is unknown there")
{
    const BlsPowerState charging = bls_power_state(true, true, BatteryState::OK);
    CHECK(charging.battery_present);
    CHECK(charging.wired == BlsWired::Yes);
    CHECK(charging.charge_state == BlsChargeState::Charging);
    CHECK(charging.charge_level == BlsChargeLevel::Unknown);

    const BlsPowerState full = bls_power_state(true, false, BatteryState::OK);
    CHECK(full.wired == BlsWired::Yes);
    CHECK(full.charge_state == BlsChargeState::DischargingInactive);
    CHECK(full.charge_level == BlsChargeLevel::Unknown);

    // The charger's status without VBUS (the core already folds it into external power, but the
    // mapping does not rely on that).
    const BlsPowerState pin_only = bls_power_state(false, true, BatteryState::WARNING);
    CHECK(pin_only.wired == BlsWired::Yes);
    CHECK(pin_only.charge_state == BlsChargeState::Charging);
    CHECK(pin_only.charge_level == BlsChargeLevel::Unknown);
}

TEST_CASE("battery_status: power state bit layout (BAS 1.1 / GSS battery_level_status)")
{
    BlsPowerState p{};
    CHECK(encode_power_state(p) == 0x0000);
    p.battery_present = true;
    CHECK(encode_power_state(p) == 0x0001);
    p.wired = BlsWired::Yes;
    CHECK(encode_power_state(p) == 0x0003);
    p.wired = BlsWired::Unknown;
    CHECK(encode_power_state(p) == 0x0005);
    p.wired = BlsWired::No;
    p.charge_state = BlsChargeState::Charging;
    CHECK(encode_power_state(p) == 0x0021);
    p.charge_state = BlsChargeState::DischargingActive;
    CHECK(encode_power_state(p) == 0x0041);
    p.charge_state = BlsChargeState::DischargingInactive;
    CHECK(encode_power_state(p) == 0x0061);
    p.charge_state = BlsChargeState::Unknown;
    p.charge_level = BlsChargeLevel::Good;
    CHECK(encode_power_state(p) == 0x0081);
    p.charge_level = BlsChargeLevel::Low;
    CHECK(encode_power_state(p) == 0x0101);
    p.charge_level = BlsChargeLevel::Critical;
    CHECK(encode_power_state(p) == 0x0181);
}

TEST_CASE("battery_status: the values on air for the product's states")
{
    // On the battery, good: present | discharging active | good = 0x00C1.
    using V = std::array<std::uint8_t, kBlsValueSize>;
    CHECK(encode_bls_value(bls_power_state(false, false, BatteryState::OK)) == V{0x00, 0xC1, 0x00});
    // Low: 0x0141; critical: 0x01C1.
    CHECK(encode_bls_value(bls_power_state(false, false, BatteryState::WARNING)) == V{0x00, 0x41, 0x01});
    CHECK(encode_bls_value(bls_power_state(false, false, BatteryState::LOW_BATTERY)) == V{0x00, 0xC1, 0x01});
    // USB, charging: present | wired yes | charging = 0x0023.
    CHECK(encode_bls_value(bls_power_state(true, true, BatteryState::OK)) == V{0x00, 0x23, 0x00});
    // USB, charge complete: present | wired yes | discharging inactive = 0x0063.
    CHECK(encode_bls_value(bls_power_state(true, false, BatteryState::OK)) == V{0x00, 0x63, 0x00});
}

TEST_CASE("battery_status: changed_fields names exactly the fields that differ")
{
    const BlsPowerState bat = bls_power_state(false, false, BatteryState::OK);
    const BlsPowerState usb = bls_power_state(true, true, BatteryState::OK);
    const BlsPowerState full = bls_power_state(true, false, BatteryState::OK);
    const BlsPowerState low = bls_power_state(false, false, BatteryState::WARNING);
    CHECK(changed_fields(bat, bat) == 0);
    CHECK(changed_fields(kBlsInitial, bat) == (kBlsPresent | kBlsChargeState | kBlsChargeLevel));
    CHECK(changed_fields(bat, usb) == (kBlsWired | kBlsChargeState | kBlsChargeLevel));
    CHECK(changed_fields(usb, full) == kBlsChargeState);
    CHECK(changed_fields(bat, low) == kBlsChargeLevel);
    BlsPowerState gone = bat;
    gone.battery_present = false;
    CHECK(changed_fields(bat, gone) == kBlsPresent);
    CHECK(bat == bat);
    CHECK(bat != usb);
    CHECK_FALSE(bat != bat);
}

namespace {
using Fields = std::vector<BlsField>;
Fields order(const BlsPowerState &from, const BlsPowerState &to)
{
    const BlsSetOrder o = bls_set_order(from, to);
    return Fields(o.fields.begin(), o.fields.begin() + static_cast<long>(o.count));
}
} // namespace

TEST_CASE("battery_status: setter order for each transition")
{
    const BlsPowerState bat = bls_power_state(false, false, BatteryState::OK);
    const BlsPowerState low = bls_power_state(false, false, BatteryState::WARNING);
    const BlsPowerState charging = bls_power_state(true, true, BatteryState::OK);
    const BlsPowerState full = bls_power_state(true, false, BatteryState::OK);

    // Start-up: present first, then the rest.
    CHECK(order(kBlsInitial, bat) == Fields{kBlsPresent, kBlsChargeState, kBlsChargeLevel});
    // (charge level: unknown on USB, as in the initial value, so not set)
    CHECK(order(kBlsInitial, charging) == Fields{kBlsPresent, kBlsWired, kBlsChargeState});
    // USB plugged in: wired first.
    CHECK(order(bat, charging) == Fields{kBlsWired, kBlsChargeState, kBlsChargeLevel});
    CHECK(order(bat, full) == Fields{kBlsWired, kBlsChargeState, kBlsChargeLevel});
    // USB unplugged: wired last.
    CHECK(order(charging, bat) == Fields{kBlsChargeState, kBlsChargeLevel, kBlsWired});
    CHECK(order(full, low) == Fields{kBlsChargeState, kBlsChargeLevel, kBlsWired});
    // No change of external power.
    CHECK(order(charging, full) == Fields{kBlsChargeState});
    CHECK(order(bat, low) == Fields{kBlsChargeLevel});
    CHECK(order(bat, bat).empty());
    // Battery Present going away comes last.
    BlsPowerState gone = full;
    gone.battery_present = false;
    CHECK(order(charging, gone) == Fields{kBlsChargeState, kBlsPresent});
}

TEST_CASE("battery_status: replaying the order never shows charging without external power")
{
    const BlsPowerState states[] = {
        kBlsInitial,
        bls_power_state(false, false, BatteryState::OK),
        bls_power_state(false, false, BatteryState::LOW_BATTERY),
        bls_power_state(true, true, BatteryState::OK),
        bls_power_state(true, false, BatteryState::OK),
    };
    for (const BlsPowerState &from : states) {
        for (const BlsPowerState &to : states) {
            BlsPowerState cur = from;
            const BlsSetOrder o = bls_set_order(from, to);
            for (std::size_t i = 0; i < o.count; ++i) {
                switch (o.fields[i]) {
                case kBlsPresent:
                    cur.battery_present = to.battery_present;
                    break;
                case kBlsWired:
                    cur.wired = to.wired;
                    break;
                case kBlsChargeState:
                    cur.charge_state = to.charge_state;
                    break;
                case kBlsChargeLevel:
                    cur.charge_level = to.charge_level;
                    break;
                }
                // Charging, or idle on USB, only while wired power is reported.
                const bool needs_power = cur.charge_state == BlsChargeState::Charging ||
                                         cur.charge_state == BlsChargeState::DischargingInactive;
                CHECK((!needs_power || cur.wired == BlsWired::Yes));
            }
            CHECK(cur == to);
        }
    }
}
