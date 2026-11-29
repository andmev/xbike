// screen_font: the shape contract of the bitmap tables (src/screen_font.h). Added by the mutation
// campaign (docs/mutation-report.md): the golden screens use only some glyphs and digits, so a width,
// height or segment change in the others went unseen.
#include <cstdint>
#include <string>

#include "../src/screen_font.h"
#include "third_party/doctest.h"

using namespace xbike;

namespace {

// Bits at or above `width` would be drawn outside the glyph's cell.
bool fits(const font::Bitmap& b) {
  for (std::size_t r = 0; r < b.rows.size(); ++r) {
    if ((b.rows[r] >> b.width) != 0) return false;
    if (r >= b.height && b.rows[r] != 0) return false;
  }
  return true;
}

// Standard seven-segment letters per digit, written out independently of the table.
std::uint8_t segments(const char* lit) {
  std::uint8_t v = 0;
  for (const char* p = lit; *p != '\0'; ++p) v = static_cast<std::uint8_t>(v | (1u << (*p - 'a')));
  return v;
}

}  // namespace

TEST_CASE("screen_font: every glyph is 7 rows; letters, digits and signs 5 wide, the narrow ones as drawn") {
  const std::string wide = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+/%?";
  for (char c : wide) {
    CAPTURE(c);
    const font::Bitmap& b = font::glyph(c);
    CHECK(b.width == 5);
    CHECK(b.height == font::kGlyphHeight);
    CHECK(fits(b));
  }
  const struct {
    char c;
    int width;
  } narrow[] = {{' ', 3}, {'-', 4}, {'.', 2}, {':', 2}};
  for (const auto& n : narrow) {
    CAPTURE(n.c);
    const font::Bitmap& b = font::glyph(n.c);
    CHECK(b.width == n.width);
    CHECK(b.height == font::kGlyphHeight);
    CHECK(fits(b));
  }
  CHECK(&font::glyph('?') != &font::glyph('A'));
}

TEST_CASE("screen_font: lower case is drawn as upper case at both ends of the alphabet; others are '?'") {
  CHECK(&font::glyph('a') == &font::glyph('A'));
  CHECK(&font::glyph('m') == &font::glyph('M'));
  CHECK(&font::glyph('z') == &font::glyph('Z'));
  CHECK(&font::glyph('{') == &font::glyph('?'));
  CHECK(&font::glyph('`') == &font::glyph('?'));
  CHECK(&font::glyph('\0') == &font::glyph('?'));
}

TEST_CASE("screen_font: seven-segment digits are the standard ones (bit 0..6 = a..g)") {
  const char* want[10] = {"abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg"};
  for (int d = 0; d < 10; ++d) {
    CAPTURE(d);
    CHECK(font::digit_segments(d) == segments(want[d]));
  }
  CHECK(font::kSegmentDash == segments("g"));
}

TEST_CASE("screen_font: status icons keep their size and stay inside it") {
  CHECK(font::kBluetooth.width == 5);
  CHECK(font::kBluetooth.height == 9);
  CHECK(font::kCross.width == 7);
  CHECK(font::kCross.height == 7);
  CHECK(font::kBolt.width == 5);
  CHECK(font::kBolt.height == 9);
  CHECK(fits(font::kBluetooth));
  CHECK(fits(font::kCross));
  CHECK(fits(font::kBolt));
}
