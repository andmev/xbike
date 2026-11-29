#pragma once
// Test-only "reference receiver": decodes crank fields from CSC / CPS packets and computes
// cadence the way a collector (Apple Watch) does, with uint16 wrap-around deltas.
#include <array>
#include <cstdint>

namespace ref {

struct Crank {
  std::uint16_t revs;
  std::uint16_t time;  // 1/1024 s
};

inline std::uint16_t le16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

inline Crank decode_csc(const std::array<std::uint8_t, 5>& p) { return {le16(&p[1]), le16(&p[3])}; }
inline Crank decode_cps(const std::array<std::uint8_t, 8>& p) { return {le16(&p[4]), le16(&p[6])}; }

struct Delta {
  std::uint16_t revs;
  std::uint16_t time;
};

// Unsigned 16-bit subtraction = wrap-correct delta.
inline Delta delta(const Crank& now, const Crank& prev) {
  return {static_cast<std::uint16_t>(now.revs - prev.revs), static_cast<std::uint16_t>(now.time - prev.time)};
}

// rpm = delta revs * 1024 * 60 / delta time; only valid when delta time != 0.
inline double cadence_rpm(const Delta& d) {
  return static_cast<double>(d.revs) * 1024.0 * 60.0 / static_cast<double>(d.time);
}

}  // namespace ref
