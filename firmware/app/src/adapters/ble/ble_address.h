#pragma once
// The bridge's Bluetooth address: a static random address derived from the chip's factory device
// ID (FICR DEVICEID), never stored in settings, so that a settings wipe, a reflash or a Matter
// factory reset never changes it (docs/firmware-architecture.md 5.2, edge case B7).
//
// Pure functions, no Zephyr includes: unit-tested on the host (firmware/app/tests/host).
//
// Derivation (fixed forever: changing it changes every bridge's address and every Watch must pair
// again):
//   h = FNV-1a 64 over the ASCII salt "xbike-ble-addr-v1" followed by the device ID bytes
//   addr[0..5] = h bytes 0..5 (little-endian like bt_addr_t: addr[5] is the most significant)
//   addr[5] |= 0xC0          top two bits 11 = static random address (Core spec Vol 6 Part B 1.3.2.1)
//   the 46 random bits may be neither all 0 nor all 1 (same section): if they are, bit 0 flips.
// The salt keeps the result different from the address Nordic's controller makes from
// FICR DEVICEADDR, so the bridge is never mistaken for an older firmware on the same chip.
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike::app::ble {

using BtAddress = std::array<std::uint8_t, 6>;  // little-endian, as bt_addr_t::val

inline constexpr char kAddressSalt[] = "xbike-ble-addr-v1";

constexpr std::uint64_t fnv1a64(std::uint64_t h, const std::uint8_t *data, std::size_t len)
{
	for (std::size_t i = 0; i < len; ++i) {
		h ^= data[i];
		h *= 0x100000001b3ULL;
	}
	return h;
}

// True for a valid static random address: top bits 11, random part neither all 0 nor all 1.
constexpr bool is_static_random(const BtAddress &a)
{
	if ((a[5] & 0xC0) != 0xC0) {
		return false;
	}
	bool all_zero = (a[5] & 0x3F) == 0;
	bool all_one = (a[5] & 0x3F) == 0x3F;
	for (std::size_t i = 0; i < 5; ++i) {
		all_zero = all_zero && a[i] == 0x00;
		all_one = all_one && a[i] == 0xFF;
	}
	return !all_zero && !all_one;
}

// Sets the top two bits and repairs an all-0 / all-1 random part by flipping bit 0.
constexpr BtAddress to_static_random(BtAddress a)
{
	a[5] = static_cast<std::uint8_t>(a[5] | 0xC0);
	if (!is_static_random(a)) {
		a[0] = static_cast<std::uint8_t>(a[0] ^ 0x01);  // all 0 -> ...01, all 1 -> ...FE
	}
	return a;
}

// The address for a device ID of `len` bytes (8 on the nRF52840). Deterministic.
constexpr BtAddress static_address_from_device_id(const std::uint8_t *id, std::size_t len)
{
	std::uint64_t h = 0xcbf29ce484222325ULL;  // FNV-1a 64 offset basis
	for (std::size_t i = 0; i + 1 < sizeof(kAddressSalt); ++i) {
		const std::uint8_t c = static_cast<std::uint8_t>(kAddressSalt[i]);
		h = fnv1a64(h, &c, 1);
	}
	h = fnv1a64(h, id, len);
	BtAddress a{};
	for (std::size_t i = 0; i < a.size(); ++i) {
		a[i] = static_cast<std::uint8_t>(h >> (8 * i));
	}
	return to_static_random(a);
}

// The last two bytes of the address as it is printed ("C3:..:AB:CD" -> 0xABCD), for the
// information screen: enough to tell two bridges apart.
constexpr std::uint16_t address_tail(const BtAddress &a)
{
	return static_cast<std::uint16_t>((a[1] << 8) | a[0]);
}

} // namespace xbike::app::ble
