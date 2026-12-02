// The fixed Bluetooth address (edge case B7): ble/ble_address.h.
#include <cstdint>
#include <set>

#include "ble_address.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;

namespace {
BtAddress addr_for(std::uint64_t id)
{
	std::uint8_t b[8];
	for (int i = 0; i < 8; ++i) {
		b[i] = static_cast<std::uint8_t>(id >> (8 * i));
	}
	return static_address_from_device_id(b, sizeof(b));
}
std::uint64_t as_u64(const BtAddress &a)
{
	std::uint64_t v = 0;
	for (int i = 5; i >= 0; --i) {
		v = (v << 8) | a[static_cast<std::size_t>(i)];
	}
	return v;
}
} // namespace

TEST_CASE("ble_address: deterministic for the same device ID")
{
	CHECK(addr_for(0x0123456789abcdefULL) == addr_for(0x0123456789abcdefULL));
	const std::uint8_t id[8] = {1, 2, 3, 4, 5, 6, 7, 8};
	CHECK(static_address_from_device_id(id, 8) == static_address_from_device_id(id, 8));
}

TEST_CASE("ble_address: pinned value (changing the derivation would re-pair every Watch)")
{
	const std::uint8_t id[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
	constexpr BtAddress kPinned = static_address_from_device_id(
		std::array<std::uint8_t, 8>{0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef}.data(), 8);
	const BtAddress a = static_address_from_device_id(id, 8);
	CHECK(a == kPinned);  // usable at compile time
	// FNV-1a 64 of "xbike-ble-addr-v1" + id, computed independently (python, docs/diagnostics.md).
	CHECK(as_u64(a) == 0xC9837CCD4650ULL);
}

TEST_CASE("ble_address: top two bits set, i.e. a static random address")
{
	for (std::uint64_t id = 0; id < 4096; ++id) {
		const BtAddress a = addr_for(id * 0x9E3779B97F4A7C15ULL);
		REQUIRE((a[5] & 0xC0) == 0xC0);
		REQUIRE(is_static_random(a));
	}
}

TEST_CASE("ble_address: different IDs give different addresses")
{
	std::set<std::uint64_t> seen;
	for (std::uint64_t id = 0; id < 20000; ++id) {
		seen.insert(as_u64(addr_for(id)));
	}
	CHECK(seen.size() == 20000);
	// IDs that differ in one bit only.
	CHECK(addr_for(0x8000000000000000ULL) != addr_for(0));
	CHECK(addr_for(1) != addr_for(0));
}

TEST_CASE("ble_address: the random part is never all 0 or all 1")
{
	CHECK(!is_static_random(BtAddress{0, 0, 0, 0, 0, 0xC0}));
	CHECK(!is_static_random(BtAddress{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
	CHECK(!is_static_random(BtAddress{1, 2, 3, 4, 5, 0x40}));  // top bits 01 = resolvable
	CHECK(is_static_random(BtAddress{1, 0, 0, 0, 0, 0xC0}));

	// The inputs are run-time values: with constant arguments the compiler folds the call, and the repair
	// branch never ran in the test binary (it showed as uncovered).
	BtAddress in{};
	const BtAddress zero = to_static_random(in);
	CHECK(zero == BtAddress{1, 0, 0, 0, 0, 0xC0});
	CHECK(is_static_random(zero));
	in = BtAddress{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3F};
	const BtAddress ones = to_static_random(in);
	CHECK(ones == BtAddress{0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
	CHECK(is_static_random(ones));
	// An ordinary value is only marked static.
	CHECK(to_static_random(BtAddress{1, 2, 3, 4, 5, 6}) == BtAddress{1, 2, 3, 4, 5, 0xC6});

	// The all-zero ID is not special.
	CHECK(is_static_random(addr_for(0)));
	CHECK(is_static_random(addr_for(~0ULL)));
}

TEST_CASE("ble_address: the tail is the last two bytes as printed")
{
	// bt_addr_t is little-endian: val[5] is printed first, val[0] last ("C6:05:04:03:02:01").
	CHECK(address_tail(BtAddress{0x01, 0x02, 0x03, 0x04, 0x05, 0xC6}) == 0x0201);
	CHECK(address_tail(BtAddress{0xCD, 0xAB, 0, 0, 0, 0xC0}) == 0xABCD);
}
