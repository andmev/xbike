#include "screen_font.h"

#include <screen_glyphs.h>

namespace xbike::font {

namespace g = gen;

namespace {

template <std::size_t N>
constexpr std::size_t count_of(const std::uint8_t (&)[N]) {
  return N;
}

// ---- Compile-time checks of the generated tables: a bad generator run fails the build ---------------------------

constexpr std::size_t stride(std::size_t width) { return (width + 7) / 8; }

// One width, one offset and one character per glyph; offsets ascending and every glyph's rows inside `bits`; each
// glyph exactly `cell_width` wide when that is given (the tabular numerals), at most 5 otherwise (captions).
template <std::size_t W, std::size_t O, std::size_t C, std::size_t B>
constexpr bool face_ok(const std::uint8_t (&widths)[W], const std::uint16_t (&offsets)[O], const char (&chars)[C],
                       const std::uint8_t (&)[B], std::uint8_t height, std::size_t cell_width) {
  if (W != O || C != W + 1 || chars[W] != '\0' || height == 0) return false;
  std::size_t next = 0;
  for (std::size_t i = 0; i < W; ++i) {
    if (widths[i] == 0 || (cell_width != 0 ? widths[i] != cell_width : widths[i] > 5)) return false;
    if (offsets[i] != next) return false;
    next = offsets[i] + stride(widths[i]) * height;
    if (next > B) return false;
  }
  return next == B;
}

template <std::size_t B>
constexpr bool bitmap_ok(const std::uint8_t (&)[B], std::uint8_t width, std::uint8_t height) {
  return width > 0 && height > 0 && stride(width) * height == B;
}

static_assert(face_ok(g::kLargeWidths, g::kLargeOffsets, g::kLargeChars, g::kLargeBits, g::kLargeHeight, 22) &&
                  g::kLargeHeight == 39,
              "large numerals: 22 x 39 cells");
static_assert(face_ok(g::kMediumWidths, g::kMediumOffsets, g::kMediumChars, g::kMediumBits, g::kMediumHeight, 10) &&
                  g::kMediumHeight == 15,
              "medium numerals: 10 x 15 cells");
static_assert(face_ok(g::kCaptionWidths, g::kCaptionOffsets, g::kCaptionChars, g::kCaptionBits, g::kCaptionHeight,
                      0) &&
                  g::kCaptionHeight == 5,
              "captions: 5 rows, at most 5 columns");
static_assert(bitmap_ok(g::kWordmarkBits, g::kWordmarkWidth, g::kWordmarkHeight) && g::kWordmarkWidth <= 125 &&
                  g::kWordmarkHeight <= 24,
              "wordmark");
static_assert(bitmap_ok(g::kBluetoothBits, g::kBluetoothWidth, g::kBluetoothHeight) && g::kBluetoothHeight <= 8,
              "Bluetooth rune: inside the caption band");
static_assert(bitmap_ok(g::kBoltBits, g::kBoltWidth, g::kBoltHeight) && g::kBoltHeight <= 8, "bolt");
static_assert(bitmap_ok(g::kCheckBits, g::kCheckWidth, g::kCheckHeight) && g::kCheckHeight <= 8, "check");

bool find(const Face& face, char c, Glyph& out) {
  for (std::size_t i = 0; i < face.count; ++i) {
    if (face.chars[i] == c) {
      out = Glyph{face.widths[i], face.height, face.bits + face.offsets[i]};
      return true;
    }
  }
  return false;
}

}  // namespace

Glyph glyph(const Face& face, char c) {
  const char upper = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
  Glyph found;
  if (find(face, upper, found) || find(face, '?', found)) return found;
  return Glyph{0, face.height, nullptr};
}

const Face kLarge{g::kLargeChars, count_of(g::kLargeWidths), g::kLargeWidths, g::kLargeOffsets, g::kLargeBits,
                  g::kLargeHeight};
const Face kMedium{g::kMediumChars, count_of(g::kMediumWidths), g::kMediumWidths, g::kMediumOffsets, g::kMediumBits,
                   g::kMediumHeight};
const Face kCaption{g::kCaptionChars, count_of(g::kCaptionWidths), g::kCaptionWidths, g::kCaptionOffsets,
                    g::kCaptionBits, g::kCaptionHeight};

const Glyph kWordmark{g::kWordmarkWidth, g::kWordmarkHeight, g::kWordmarkBits};
const Glyph kBluetooth{g::kBluetoothWidth, g::kBluetoothHeight, g::kBluetoothBits};
const Glyph kBolt{g::kBoltWidth, g::kBoltHeight, g::kBoltBits};
const Glyph kCheck{g::kCheckWidth, g::kCheckHeight, g::kCheckBits};

}  // namespace xbike::font
