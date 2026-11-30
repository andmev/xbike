// The advertising packet and Apple's advertising rules (ADG R32u1 57.4, 57.5): ble/adv_data.h
// (audit rows A5-A10).
#include <cstdint>
#include <cstring>
#include <vector>

#include <xbike/adv_policy.h>

#include "adv_data.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;

TEST_CASE("adv_data: the exact payload for \"Xbike\" at 0 dBm (23 of 31 bytes)")
{
    const AdvPayload p = encode_adv_payload("Xbike", 5, 0);
    const std::vector<std::uint8_t> want = {
        0x02, 0x01, 0x06,                    // Flags: LE General Discoverable, no BR/EDR
        0x05, 0x03, 0x16, 0x18, 0x18, 0x18,  // complete 16-bit UUIDs: 0x1816, 0x1818
        0x03, 0x19, 0x84, 0x04,              // Appearance 0x0484 Cycling: Power Sensor
        0x02, 0x0A, 0x00,                    // TX Power Level 0 dBm
        0x06, 0x09, 'X', 'b', 'i', 'k', 'e', // Complete Local Name
    };
    REQUIRE(p.len == want.size());
    CHECK(std::vector<std::uint8_t>(p.bytes.begin(), p.bytes.begin() + static_cast<long>(p.len)) == want);
    CHECK(adv_payload_size(5) == 23);
}

TEST_CASE("adv_data: walking the AD structures (how the adapter builds its bt_data array)")
{
    constexpr AdvPayload p = encode_adv_payload("Xbike", 5, -4);
    static_assert(ad_count(p) == kAdvStructures, "five structures");
    CHECK(ad_count(p) == 5);
    const std::size_t off[] = {0, 3, 9, 13, 16};
    const std::uint8_t type[] = {kAdTypeFlags, kAdTypeUuid16All, kAdTypeAppearance, kAdTypeTxPower,
                     kAdTypeNameComplete};
    const std::uint8_t len[] = {1, 4, 2, 1, 5};
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(ad_offset(p, i) == off[i]);
        CHECK(ad_type(p, i) == type[i]);
        CHECK(ad_data_len(p, i) == len[i]);
    }
    CHECK(p.bytes[ad_offset(p, 3) + 2] == 0xFC);  // the TX power value
    // Past the end: offset = len, no type, no data.
    CHECK(ad_offset(p, 5) == p.len);
    CHECK(ad_type(p, 5) == 0);
    CHECK(ad_data_len(p, 5) == 0);
    // An invalid name gives an empty payload: no structures.
    constexpr AdvPayload bad = encode_adv_payload("a;b", 3, 0);
    CHECK(ad_count(bad) == 0);
    CHECK(ad_type(bad, 0) == 0);
    // A full 31-byte payload: the last structure ends exactly at 31.
    constexpr AdvPayload full = encode_adv_payload("ABCDEFGHIJKLM", 13, 0);
    CHECK(ad_count(full) == 5);
    CHECK(ad_data_len(full, 4) == 13);
    CHECK(ad_type(full, 5) == 0);
}

TEST_CASE("adv_data: the TX power byte is the signed dBm value")
{
    CHECK(encode_adv_payload("Xbike", 5, 8).bytes[15] == 0x08);
    CHECK(encode_adv_payload("Xbike", 5, -4).bytes[15] == 0xFC);
    CHECK(encode_adv_payload("Xbike", 5, -40).bytes[15] == 0xD8);
}

TEST_CASE("adv_data: the payload size counts every AD structure's length and type bytes")
{
    CHECK(ad_structure_size(0) == 2);
    CHECK(ad_structure_size(5) == 7);
    CHECK(adv_payload_size(0) == 18);  // 16 bytes of other structures + the name's 2
    // 31 - 18 = 13 bytes are left for the name.
    CHECK(adv_payload_size(13) == 31);
    CHECK(adv_payload_size(14) == 32);
}

TEST_CASE("adv_data: local name rules (no ':' or ';', not empty, fits the packet)")
{
    CHECK(valid_local_name("Xbike", 5));
    CHECK_FALSE(valid_local_name("", 0));
    CHECK_FALSE(valid_local_name("X:bike", 6));
    CHECK_FALSE(valid_local_name("Xbike;", 6));
    CHECK_FALSE(valid_local_name("Xb\0ke", 5));
    CHECK(valid_local_name("ABCDEFGHIJKLM", 13));   // 13 bytes: 31 exactly
    CHECK_FALSE(valid_local_name("ABCDEFGHIJKLMN", 14));
    CHECK(encode_adv_payload("X:bike", 6, 0).len == 0);
    CHECK(encode_adv_payload("ABCDEFGHIJKLM", 13, 0).len == 31);
}

TEST_CASE("adv_data: Apple's interval list in 0.625 ms units")
{
    const double ms[] = {152.5, 211.25, 318.75, 417.5, 546.25, 760, 852.5, 1022.5, 1285};
    REQUIRE(sizeof(ms) / sizeof(ms[0]) == sizeof(kAppleSlowAdvIntervals) / sizeof(kAppleSlowAdvIntervals[0]));
    for (std::size_t i = 0; i < sizeof(ms) / sizeof(ms[0]); ++i) {
        CHECK(kAppleSlowAdvIntervals[i] * 0.625 == ms[i]);
        CHECK(is_apple_slow_adv_interval(kAppleSlowAdvIntervals[i]));
    }
    CHECK_FALSE(is_apple_slow_adv_interval(1600));  // 1000 ms: not on the list
    CHECK_FALSE(is_apple_slow_adv_interval(32));
    CHECK(is_apple_fast_adv_interval(32));
    CHECK(kAppleFastAdvInterval * 0.625 == 20.0);
    CHECK_FALSE(is_apple_fast_adv_interval(48));
}

TEST_CASE("adv_data: the core's advertising schedule uses exactly Apple's intervals")
{
    const xbike::AdvConfig cfg{};
    CHECK(is_apple_fast_adv_interval(cfg.fast_interval_units));
    CHECK(is_apple_slow_adv_interval(cfg.slow_interval_units));
    CHECK(cfg.slow_interval_units == 1636);  // 1022.5 ms
    CHECK(cfg.fast_duration_ticks >= kAppleFastAdvMinSeconds * xbike::kTicksPerSecond);
}
