// screen_font: the shape contract that src/screen_font.h documents (5 x 7 text, narrower space and
// punctuation, lower case drawn as upper case, '?' for the rest, seven-segment bits a..g, icons at most 9
// rows). The font is private to the core library, so this includes its header. Added by the mutation
// campaign (docs/mutation-report.md): the golden screens use only some glyphs and digits.
#include <cstdint>
#include <string>

#include "../src/screen_font.h"
#include "third_party/doctest.h"

using namespace xbike;

namespace {

// Bits at or above `width`, or rows below `height`, would be drawn outside the glyph's cell.
bool fits(const font::Bitmap& b) {
  for (std::size_t r = 0; r < b.rows.size(); ++r) {
    if ((b.rows[r] >> b.width) != 0) return false;
    if (r >= b.height && b.rows[r] != 0) return false;
  }
  return true;
}

bool same(const font::Bitmap& a, const font::Bitmap& b) {
  return a.width == b.width && a.height == b.height && a.rows == b.rows;
}

std::uint8_t segments(const char* lit) {
  std::uint8_t v = 0;
  for (const char* p = lit; *p != '\0'; ++p) v = static_cast<std::uint8_t>(v | (1u << (*p - 'a')));
  return v;
}

}  // namespace

TEST_CASE("screen_font: letters and digits are 5 x 7, space and punctuation narrower, all inside their cell") {
  for (char c : std::string("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ")) {
    CAPTURE(c);
    const font::Bitmap& b = font::glyph(c);
    CHECK(b.width == 5);
    CHECK(b.height == font::kGlyphHeight);
    CHECK(fits(b));
  }
  for (char c : std::string(" -.:+/%?")) {
    CAPTURE(c);
    const font::Bitmap& b = font::glyph(c);
    CHECK(b.width <= 5);
    CHECK(b.height == font::kGlyphHeight);
    CHECK(fits(b));
  }
  CHECK(font::glyph(' ').width < 5);
  CHECK(font::glyph('.').width < 5);
  CHECK(font::glyph(':').width < 5);
  CHECK_FALSE(same(font::glyph('?'), font::glyph('A')));
}

TEST_CASE("screen_font: lower case is drawn as upper case at both ends of the alphabet; others as '?'") {
  CHECK(same(font::glyph('a'), font::glyph('A')));
  CHECK(same(font::glyph('m'), font::glyph('M')));
  CHECK(same(font::glyph('z'), font::glyph('Z')));
  CHECK(same(font::glyph('{'), font::glyph('?')));
  CHECK(same(font::glyph('`'), font::glyph('?')));
  CHECK(same(font::glyph('\0'), font::glyph('?')));
  CHECK_FALSE(same(font::glyph('a'), font::glyph('?')));
  CHECK_FALSE(same(font::glyph('z'), font::glyph('?')));
}

TEST_CASE("screen_font: seven-segment digits are the standard ones (bit 0..6 = a..g)") {
  const char* want[10] = {"abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg"};
  for (int d = 0; d < 10; ++d) {
    CAPTURE(d);
    CHECK(font::digit_segments(d) == segments(want[d]));
  }
  CHECK(font::kSegmentDash == segments("g"));
}

TEST_CASE("screen_font: status icons fit the 9-row strip and stay inside their size") {
  for (const font::Bitmap* b : {&font::kBluetooth, &font::kCross, &font::kBolt}) {
    CHECK(b->height <= 9);
    CHECK(fits(*b));
  }
}
