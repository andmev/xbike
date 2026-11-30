// The Device Information serial number: ble/serial_number.h (audit row G4).
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "ble_address.h"
#include "serial_number.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;

namespace {
std::string hex(const Sha256Digest &d)
{
    static const char *k = "0123456789abcdef";
    std::string s;
    for (const std::uint8_t b : d) {
        s += k[b >> 4];
        s += k[b & 15];
    }
    return s;
}
std::string sha(const std::string &m)
{
    return hex(sha256(reinterpret_cast<const std::uint8_t *>(m.data()), m.size()));
}
std::string serial_for(std::uint64_t id)
{
    std::uint8_t b[8];
    for (int i = 0; i < 8; ++i) {
        b[i] = static_cast<std::uint8_t>(id >> (8 * i));
    }
    return serial_from_device_id(b, sizeof(b)).data();
}
} // namespace

TEST_CASE("serial_number: SHA-256 known answers (FIPS 180-4 examples, padding edges)")
{
    // Reference values: Python hashlib.
    CHECK(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // 55 bytes: the length still fits the first block; 56: it needs a second block; 64: a full
    // block, then a padding block; 119: two blocks of data minus padding; 1000: many blocks.
    CHECK(sha(std::string(55, 'a')) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(sha(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    CHECK(sha(std::string(64, 'a')) == "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    CHECK(sha(std::string(119, 'a')) == "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb");
    CHECK(sha(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

TEST_CASE("serial_number: pinned value (changing the derivation changes every bridge's serial)")
{
    // hashlib.sha256(b"xbike-serial-v1" + bytes.fromhex("0123456789abcdef")).hexdigest()[:16].upper()
    CHECK(serial_for(0xefcdab8967452301ULL) == "D5C77D67A512FA5A");
    CHECK(serial_for(0) == "89507A69AAE95CB2");
}

TEST_CASE("serial_number: 16 upper-case hex digits, NUL-terminated, deterministic")
{
    for (std::uint64_t id = 0; id < 2000; ++id) {
        const SerialString s = serial_from_device_id(
            reinterpret_cast<const std::uint8_t *>(&id), sizeof(id));
        REQUIRE(s[kSerialDigits] == '\0');
        REQUIRE(std::strlen(s.data()) == kSerialDigits);
        for (std::size_t i = 0; i < kSerialDigits; ++i) {
            const char c = s[i];
            REQUIRE(((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')));
        }
        REQUIRE(std::string(s.data()) ==
                serial_from_device_id(reinterpret_cast<const std::uint8_t *>(&id), sizeof(id)).data());
    }
}

TEST_CASE("serial_number: does not contain the device ID and differs from the address")
{
    const std::uint8_t id[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    const std::string s = serial_from_device_id(id, 8).data();
    CHECK(s.find("0123456789") == std::string::npos);
    CHECK(s.find("EFCDAB89") == std::string::npos);
    // Nor the address digits (another salt, another function).
    const BtAddress a = static_address_from_device_id(id, 8);
    char addr_hex[13];
    for (int i = 0; i < 6; ++i) {
        static const char *k = "0123456789ABCDEF";
        addr_hex[2 * i] = k[a[static_cast<std::size_t>(5 - i)] >> 4];
        addr_hex[2 * i + 1] = k[a[static_cast<std::size_t>(5 - i)] & 15];
    }
    addr_hex[12] = '\0';
    CHECK(s.find(addr_hex) == std::string::npos);
}

TEST_CASE("serial_number: different IDs give different serials; every byte of the ID counts")
{
    std::set<std::string> seen;
    for (std::uint64_t id = 0; id < 5000; ++id) {
        seen.insert(serial_for(id * 0x9E3779B97F4A7C15ULL));
    }
    CHECK(seen.size() == 5000);
    const std::string base = serial_for(0);
    for (int byte = 0; byte < 8; ++byte) {
        CHECK(serial_for(1ULL << (8 * byte)) != base);
    }
}

TEST_CASE("serial_number: ID length is part of the input; longer IDs are cut at 16 bytes")
{
    const std::uint8_t id[20] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    CHECK(std::string(serial_from_device_id(id, 8).data()) != serial_from_device_id(id, 7).data());
    CHECK(std::string(serial_from_device_id(id, 16).data()) == serial_from_device_id(id, 20).data());
    CHECK(std::string(serial_from_device_id(id, 0).data()) == serial_from_device_id(nullptr, 0).data());
}
