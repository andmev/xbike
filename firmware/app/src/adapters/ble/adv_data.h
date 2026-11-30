#pragma once
// The advertising packet of the bridge and Apple's rules for it (Accessory Design Guidelines R32
// Update 1, sections 57.2-57.5; docs/apple-ble-compliance.md rows A3-A10).
//
// Pure, no Zephyr includes: unit-tested on the host (firmware/app/tests/host/test_adv_data.cpp).
// The adapter builds its bt_data array from these constants and static_asserts that the AD type
// codes equal Zephyr's BT_DATA_* values and that the payload fits.
//
// Payload, in this order (Core Supplement Part A; each AD structure = length, type, data):
//   Flags 0x01             1 byte   0x06 = LE General Discoverable | BR/EDR not supported
//   16-bit UUIDs 0x03      4 bytes  0x1816 Cycling Speed and Cadence, 0x1818 Cycling Power
//   Appearance 0x19        2 bytes  0x0484 Cycling: Power Sensor
//   TX Power Level 0x0A    1 byte   the controller's configured TX power in dBm (signed)
//   Complete Local Name    n bytes  CONFIG_BT_DEVICE_NAME ("Xbike")
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike::app::ble {

constexpr std::size_t kLegacyAdvMax = 31;  // legacy ADV_IND AdvData

constexpr std::uint8_t kAdTypeFlags = 0x01;
constexpr std::uint8_t kAdTypeUuid16All = 0x03;
constexpr std::uint8_t kAdTypeNameComplete = 0x09;
constexpr std::uint8_t kAdTypeTxPower = 0x0A;
constexpr std::uint8_t kAdTypeAppearance = 0x19;

constexpr std::uint8_t kAdFlagsValue = 0x06;  // 0x02 LE General Discoverable | 0x04 BR/EDR not supported
constexpr std::uint16_t kUuidCsc = 0x1816;
constexpr std::uint16_t kUuidCps = 0x1818;
// 0x0484 "Cycling: Power Sensor" (Assigned Numbers 2.6.3: category 0x012 << 6 | sub-category 0x04).
constexpr std::uint16_t kAppearance = 0x0484;

constexpr std::size_t ad_structure_size(std::size_t data_len) { return 2 + data_len; }

constexpr std::size_t adv_payload_size(std::size_t name_len)
{
    return ad_structure_size(1) + ad_structure_size(4) + ad_structure_size(2) +
           ad_structure_size(1) + ad_structure_size(name_len);
}

// ADG 57.4: the Local Name should not contain ':' or ';'. It must also be non-empty and fit the
// packet next to the other structures.
constexpr bool valid_local_name(const char *name, std::size_t len)
{
    if (len == 0 || adv_payload_size(len) > kLegacyAdvMax) {
        return false;
    }
    for (std::size_t i = 0; i < len; ++i) {
        if (name[i] == ':' || name[i] == ';' || name[i] == '\0') {
            return false;
        }
    }
    return true;
}

struct AdvPayload {
    std::array<std::uint8_t, kLegacyAdvMax> bytes{};
    std::size_t len = 0;
};

// The bytes on air for this name and TX power, for tests, the HIL tool's expected output and the
// documentation. len = 0 if the name is not valid.
constexpr AdvPayload encode_adv_payload(const char *name, std::size_t name_len, std::int8_t tx_dbm)
{
    AdvPayload p{};
    if (!valid_local_name(name, name_len)) {
        return p;
    }
    std::size_t i = 0;
    auto put = [&p, &i](std::uint8_t b) { p.bytes[i++] = b; };
    put(2);
    put(kAdTypeFlags);
    put(kAdFlagsValue);
    put(5);
    put(kAdTypeUuid16All);
    put(static_cast<std::uint8_t>(kUuidCsc & 0xFF));
    put(static_cast<std::uint8_t>(kUuidCsc >> 8));
    put(static_cast<std::uint8_t>(kUuidCps & 0xFF));
    put(static_cast<std::uint8_t>(kUuidCps >> 8));
    put(3);
    put(kAdTypeAppearance);
    put(static_cast<std::uint8_t>(kAppearance & 0xFF));
    put(static_cast<std::uint8_t>(kAppearance >> 8));
    put(2);
    put(kAdTypeTxPower);
    put(static_cast<std::uint8_t>(tx_dbm));
    put(static_cast<std::uint8_t>(1 + name_len));
    put(kAdTypeNameComplete);
    for (std::size_t k = 0; k < name_len; ++k) {
        put(static_cast<std::uint8_t>(name[k]));
    }
    p.len = i;
    return p;
}

// The AD structures of a payload, for building Zephyr's bt_data array from the encoded bytes (so
// the array cannot drift from encode_adv_payload()). Index past the end: offset = len, count stops.
constexpr std::size_t kAdvStructures = 5;  // Flags, UUIDs, Appearance, TX Power, Name

constexpr std::size_t ad_offset(const AdvPayload &p, std::size_t index)
{
    std::size_t off = 0;
    for (std::size_t i = 0; i < index && off < p.len; ++i) {
        off += 1 + p.bytes[off];
    }
    return off < p.len ? off : p.len;
}

constexpr std::size_t ad_count(const AdvPayload &p)
{
    std::size_t n = 0;
    for (std::size_t off = 0; off < p.len; off += 1 + p.bytes[off]) {
        ++n;
    }
    return n;
}

// 0 for an index past the last structure.
constexpr std::uint8_t ad_type(const AdvPayload &p, std::size_t index)
{
    const std::size_t off = ad_offset(p, index);
    return off + 1 < p.len ? p.bytes[off + 1] : std::uint8_t{0};
}

constexpr std::uint8_t ad_data_len(const AdvPayload &p, std::size_t index)
{
    const std::size_t off = ad_offset(p, index);
    return off < p.len ? static_cast<std::uint8_t>(p.bytes[off] - 1) : std::uint8_t{0};
}

// ADG 57.5: advertise at 20 ms first (at least 30 s), then at one of these intervals. In units of
// 0.625 ms (the HCI unit): 152.5, 211.25, 318.75, 417.5, 546.25, 760, 852.5, 1022.5, 1285 ms.
constexpr std::uint16_t kAppleFastAdvInterval = 32;  // 20 ms
constexpr std::uint16_t kAppleSlowAdvIntervals[] = {244, 338, 510, 668, 874, 1216, 1364, 1636, 2056};

constexpr bool is_apple_slow_adv_interval(std::uint16_t units)
{
    for (const std::uint16_t v : kAppleSlowAdvIntervals) {
        if (v == units) {
            return true;
        }
    }
    return false;
}

constexpr bool is_apple_fast_adv_interval(std::uint16_t units) { return units == kAppleFastAdvInterval; }

// ADG 57.5 "for at least 30 seconds", in seconds.
constexpr std::uint32_t kAppleFastAdvMinSeconds = 30;

} // namespace xbike::app::ble
