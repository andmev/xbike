#pragma once
// The Device Information Serial Number String (0x2A25) of the bridge: derived from the chip's
// factory device ID (FICR DEVICEID) through a one-way function, so the raw ID never leaves the
// chip, and stable across reboots, reflashes and settings wipes (nothing is stored). Apple ADG
// R32u1 57.12.3 (docs/apple-ble-compliance.md row G4).
//
// Pure, no Zephyr includes: unit-tested on the host (firmware/app/tests/host/test_serial_number.cpp).
//
// Derivation (fixed forever: Health may record the serial with each sample):
//   d = SHA-256( ASCII "xbike-serial-v1" || device ID bytes )
//   serial = the first 8 bytes of d as 16 upper-case hex digits, e.g. "3F9A0C21D4E5B677"
// DECISION: SHA-256 rather than the FNV-1a of ble_address.h. FNV-1a is a fast mixing function, not
// a one-way function: for an 8-byte input it can be inverted with modest effort. A cryptographic
// hash makes the serial reveal nothing about the ID beyond what the (FNV-derived) address already
// does; computed once at start-up, so its cost is a few hundred bytes of flash.
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike::app::ble {

using Sha256Digest = std::array<std::uint8_t, 32>;

// SHA-256 (FIPS 180-4) of `len` bytes. Small and allocation-free; not constant-time (the input is
// not secret against timing: it is read by the same chip that hashes it).
inline Sha256Digest sha256(const std::uint8_t *data, std::size_t len)
{
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    auto rotr = [](std::uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); };
    auto block = [&](const std::uint8_t *b) {
        std::uint32_t w[64];
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t{b[4 * i]} << 24) | (std::uint32_t{b[4 * i + 1]} << 16) |
                   (std::uint32_t{b[4 * i + 2]} << 8) | std::uint32_t{b[4 * i + 3]};
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6],
                  hh = h[7];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
            const std::uint32_t t2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = bb;
            bb = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += bb;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    };

    std::size_t i = 0;
    for (; i + 64 <= len; i += 64) {
        block(data + i);
    }
    // Padding: 0x80, zeros, then the bit length as 64-bit big-endian; one or two final blocks.
    std::uint8_t tail[128] = {};
    const std::size_t rest = len - i;
    for (std::size_t j = 0; j < rest; ++j) {
        tail[j] = data[i + j];
    }
    tail[rest] = 0x80;
    const std::size_t tail_len = rest + 1 + 8 <= 64 ? 64 : 128;
    const std::uint64_t bits = std::uint64_t{len} * 8;
    for (std::size_t j = 0; j < 8; ++j) {
        tail[tail_len - 1 - j] = static_cast<std::uint8_t>(bits >> (8 * j));
    }
    block(tail);
    if (tail_len == 128) {
        block(tail + 64);
    }

    Sha256Digest out{};
    for (std::size_t j = 0; j < 8; ++j) {
        out[4 * j] = static_cast<std::uint8_t>(h[j] >> 24);
        out[4 * j + 1] = static_cast<std::uint8_t>(h[j] >> 16);
        out[4 * j + 2] = static_cast<std::uint8_t>(h[j] >> 8);
        out[4 * j + 3] = static_cast<std::uint8_t>(h[j]);
    }
    return out;
}

inline constexpr char kSerialSalt[] = "xbike-serial-v1";
constexpr std::size_t kSerialDigits = 16;
constexpr std::size_t kMaxDeviceIdLen = 16;  // hwinfo_get_device_id() buffer; 8 bytes on the nRF52840

using SerialString = std::array<char, kSerialDigits + 1>;  // NUL-terminated

// The serial for a device ID of `len` bytes (at most kMaxDeviceIdLen; longer IDs are cut).
inline SerialString serial_from_device_id(const std::uint8_t *id, std::size_t len)
{
    constexpr std::size_t salt_len = sizeof(kSerialSalt) - 1;
    std::uint8_t msg[salt_len + kMaxDeviceIdLen] = {};
    for (std::size_t i = 0; i < salt_len; ++i) {
        msg[i] = static_cast<std::uint8_t>(kSerialSalt[i]);
    }
    const std::size_t n = len < kMaxDeviceIdLen ? len : kMaxDeviceIdLen;
    for (std::size_t i = 0; i < n; ++i) {
        msg[salt_len + i] = id[i];
    }
    const Sha256Digest d = sha256(msg, salt_len + n);
    static constexpr char kHex[] = "0123456789ABCDEF";
    SerialString s{};
    for (std::size_t i = 0; i < kSerialDigits / 2; ++i) {
        s[2 * i] = kHex[d[i] >> 4];
        s[2 * i + 1] = kHex[d[i] & 0x0F];
    }
    s[kSerialDigits] = '\0';
    return s;
}

} // namespace xbike::app::ble
