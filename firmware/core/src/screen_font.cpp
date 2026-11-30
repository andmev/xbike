#include "screen_font.h"

#include <screen_glyphs.h>

namespace xbike::font {

namespace g = gen;

namespace {

template <std::size_t N>
constexpr std::size_t count_of(const std::uint8_t (&)[N]) {
  return N;
}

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
