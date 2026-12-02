// screen_font: the lookup contract of src/screen_font.h, on top of the compile-time checks of the generated
// tables in screen_font.cpp (sizes, offsets, tabular widths). Pins what those cannot: that a lookup gives the
// right glyph's content, that no bit lies outside a glyph's width, and that the glyphs of a face differ.
// The font is private to the core library, so this includes its header.
#include <cstdint>
#include <string>

#include "../src/screen_font.h"
#include "third_party/doctest.h"
#include "xbike/ui_view.h"

using namespace xbike;

namespace {

bool same(const font::Glyph& a, const font::Glyph& b) {
  if (a.width != b.width || a.height != b.height) return false;
  for (int y = 0; y < a.height; ++y) {
    for (int x = 0; x < a.width; ++x) {
      if (a.lit(x, y) != b.lit(x, y)) return false;
    }
  }
  return true;
}

// Padding bits right of `width` in the last byte of each row must be 0: a renderer that draws whole bytes
// would otherwise light pixels outside the glyph.
bool padding_clear(const font::Glyph& g) {
  const std::size_t stride = (static_cast<std::size_t>(g.width) + 7) / 8;
  const unsigned used = g.width % 8 == 0 ? 8u : static_cast<unsigned>(g.width % 8);
  const auto mask = static_cast<std::uint8_t>(0xFFu >> used);
  for (std::size_t y = 0; y < g.height; ++y) {
    if ((g.bits[y * stride + stride - 1] & mask) != 0) return false;
  }
  return true;
}

bool any_lit(const font::Glyph& g) {
  for (int y = 0; y < g.height; ++y) {
    for (int x = 0; x < g.width; ++x) {
      if (g.lit(x, y)) return true;
    }
  }
  return false;
}

}  // namespace

TEST_CASE("screen_font: every glyph of every face is found by its character, distinct, and clean outside its width") {
  for (const font::Face* f : {&font::kLarge, &font::kMedium, &font::kCaption}) {
    const std::string chars(f->chars);
    REQUIRE(chars.size() == f->count);
    for (std::size_t i = 0; i < chars.size(); ++i) {
      CAPTURE(chars[i]);
      const font::Glyph g = font::glyph(*f, chars[i]);
      CHECK(g.height == f->height);
      CHECK(g.width == f->widths[i]);
      CHECK(g.bits == f->bits + f->offsets[i]);
      CHECK(padding_clear(g));
      if (chars[i] != ' ') CHECK(any_lit(g));
      for (std::size_t j = 0; j < i; ++j) {
        if (chars[j] == ' ' || chars[i] == ' ') continue;
        CHECK_FALSE(same(g, font::glyph(*f, chars[j])));
      }
    }
  }
}

TEST_CASE("screen_font: lower case is drawn as upper case at both ends of the alphabet; others as '?'") {
  const font::Face& f = font::kCaption;
  CHECK(same(font::glyph(f, 'a'), font::glyph(f, 'A')));
  CHECK(same(font::glyph(f, 'm'), font::glyph(f, 'M')));
  CHECK(same(font::glyph(f, 'z'), font::glyph(f, 'Z')));
  CHECK(same(font::glyph(f, '{'), font::glyph(f, '?')));
  CHECK(same(font::glyph(f, '`'), font::glyph(f, '?')));
  CHECK(same(font::glyph(f, '\0'), font::glyph(f, '?')));
  CHECK_FALSE(same(font::glyph(f, 'a'), font::glyph(f, '?')));
  CHECK_FALSE(same(font::glyph(f, 'z'), font::glyph(f, '?')));
}

TEST_CASE("screen_font: a numeral face without '?' gives an empty glyph of its height for anything else") {
  for (const font::Face* f : {&font::kLarge, &font::kMedium}) {
    REQUIRE(std::string(f->chars).find('?') == std::string::npos);
    const font::Glyph g = font::glyph(*f, 'X');
    CHECK(g.height == f->height);
    CHECK(g.width == 0);
    CHECK_FALSE(any_lit(g));
  }
}

TEST_CASE("screen_font: the icons and the wordmark are clean outside their width") {
  for (const font::Glyph* g : {&font::kWordmark, &font::kBluetooth, &font::kBolt, &font::kCheck}) {
    CHECK(padding_clear(*g));
    CHECK(any_lit(*g));
  }
}

// Mutation campaign: the bitmap layout of screen_font.h, with a glyph whose width is a whole number of bytes.
TEST_CASE("screen_font: a glyph's rows are (width + 7) / 8 bytes, most significant bit leftmost; a default glyph is empty") {
  const std::uint8_t one_byte[] = {0x80, 0x01};  // 8 x 2: top left and bottom right
  const font::Glyph g{8, 2, one_byte};
  CHECK(g.lit(0, 0));
  CHECK_FALSE(g.lit(7, 0));
  CHECK_FALSE(g.lit(0, 1));
  CHECK(g.lit(7, 1));
  const std::uint8_t two_bytes[] = {0x00, 0x80, 0x01, 0x00};  // 9 x 2: a row is two bytes
  const font::Glyph h{9, 2, two_bytes};
  CHECK(h.lit(8, 0));
  CHECK_FALSE(h.lit(0, 1));
  CHECK(h.lit(7, 1));
  const font::Glyph none;
  CHECK(none.width == 0);
  CHECK(none.height == 0);
  CHECK(none.bits == nullptr);
}

// FW3.18: the medium "4" is open. Above the crossbar the left and right stems are separated by unlit pixels, so the
// numeral keeps a counter at 10 x 15 and does not fill in as a solid triangle.
TEST_CASE("screen_font: the medium '4' has an unlit gap between its stems in every row above the crossbar") {
  const font::Glyph g = font::glyph(font::kMedium, '4');
  REQUIRE(g.width > 0);
  int bar = 0;
  while (bar < g.height) {
    bool full = true;
    for (int x = 0; x < g.width - 1; ++x) full = full && g.lit(x, bar);
    if (full) break;
    ++bar;
  }
  REQUIRE(bar > 0);
  REQUIRE(bar < g.height);
  int two_stem_rows = 0;
  for (int y = 0; y < bar; ++y) {
    CHECK(g.lit(0, y));
    if (!g.lit(g.width - 2, y)) continue;  // the right stem starts below the top of the left one
    ++two_stem_rows;
    bool gap = false;
    for (int x = 1; x < g.width - 2; ++x) gap = gap || !g.lit(x, y);
    CHECK_MESSAGE(gap, "row " << y << " has no unlit pixel between the stems");
  }
  CHECK(two_stem_rows > 0);
}

// Typeface A: every word the screens draw is in the caption face (none falls back to '?'), and the kerning table
// pulls in only its pairs, lower case as upper case.
TEST_CASE("screen_font: every caption, unit and Info word is drawable with no unknown glyph") {
  const std::string chars(font::kCaption.chars);
  for (const char* word : {"LEVEL", "LEVEL?", "CHECK LEVEL", "LOW BATTERY", "INFO", "UPDATE IN", "CONNECTED", "RPM",
                           "W", "SAFE", "%", "FW", "BAT", "RST", "ADDR", " MV", "0123456789ABCDEF", "0.3.0-DEV",
                           "abcdefghijklmnopqrstuvwxyz"}) {
    CAPTURE(word);
    for (const char* p = word; *p != '\0'; ++p) {
      const char upper = (*p >= 'a' && *p <= 'z') ? static_cast<char>(*p - 'a' + 'A') : *p;
      CHECK(chars.find(upper) != std::string::npos);
    }
  }
}

TEST_CASE("screen_font: kerning pulls in its pairs by one pixel and leaves every other pair alone") {
  CHECK(font::kerning('L', 'T') == -1);
  CHECK(font::kerning('l', 'v') == -1);
  CHECK(font::kerning('T', '.') == -1);
  CHECK(font::kerning('F', '.') == -1);
  CHECK(font::kerning('T', 'L') == 0);
  CHECK(font::kerning('L', 'E') == 0);
  CHECK(font::kerning('.', 'T') == 0);
  CHECK(font::kerning('\0', '\0') == 0);
  CHECK(font::kCaptionTracking == 2);
  CHECK(font::kValueTracking == 1);
}

// The celebration's lookups (FW3.14) at their edges: as many steps as the UI model counts, a step past the last
// shows the last step's frame, a frame past the last has no pictures, and every step shows something.
TEST_CASE("screen_font: the celebration lookups are bounded at both ends") {
  CHECK(font::celebrate_steps() == kCelebrateSteps);
  const std::size_t last = font::celebrate_frame_of_step(kCelebrateSteps - 1u);
  CHECK(font::celebrate_frame_of_step(kCelebrateSteps) == last);
  CHECK(font::celebrate_frame_of_step(255) == last);
  std::size_t frames = 0;
  for (std::size_t step = 0; step < kCelebrateSteps; ++step) {
    const std::size_t frame = font::celebrate_frame_of_step(step);
    CAPTURE(step);
    CHECK(font::celebrate_item_count(frame) > 0);
    frames = frame + 1 > frames ? frame + 1 : frames;
  }
  // Past the last frame used: nothing (the generator's frames are all used by some step).
  CHECK(font::celebrate_item_count(frames) == 0);
  CHECK(font::celebrate_item_count(1000) == 0);
}
