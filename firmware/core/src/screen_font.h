#pragma once
// Bitmap tables used by screen_render (private to the core library). Own drawings, no third-party font.
#include <array>
#include <cstdint>

namespace xbike::font {

// A small one-bit picture. `rows[r]` is row r, top first; within a row, bit (width - 1 - c) is column c, so a
// binary literal reads left to right as drawn. Rows beyond `height` are unused.
struct Bitmap {
  std::uint8_t width;
  std::uint8_t height;
  std::array<std::uint8_t, 9> rows;
};

// Text: upper-case letters, digits and a few signs, 5 x 7 (space and punctuation narrower).
inline constexpr int kGlyphHeight = 7;
// The glyph for `c`; lower case is drawn as upper case, anything else unknown as '?'.
const Bitmap& glyph(char c);

// Seven-segment digits for numbers: bit 0..6 = segment a..g (a top, b top right, c bottom right, d bottom,
// e bottom left, f top left, g middle).
std::uint8_t digit_segments(int digit);  // digit 0..9
inline constexpr std::uint8_t kSegmentDash = 1u << 6;

// Status-strip icons, 9 rows tall at most.
extern const Bitmap kBluetooth;  // the Bluetooth rune
extern const Bitmap kCross;      // "not connected" mark
extern const Bitmap kBolt;       // "charging" mark

}  // namespace xbike::font
