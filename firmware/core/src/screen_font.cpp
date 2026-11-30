#include "screen_font.h"

#include <screen_glyphs.h>

#include "xbike/ui_view.h"  // kCelebrateSteps

namespace xbike::font {

namespace g = gen;

namespace {

template <typename T, std::size_t N>
constexpr std::size_t count_of(const T (&)[N]) {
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
                  g::kLargeHeight == 42,
              "large numerals: 22 x 42 cells");
static_assert(face_ok(g::kMediumWidths, g::kMediumOffsets, g::kMediumChars, g::kMediumBits, g::kMediumHeight, 11) &&
                  g::kMediumHeight == 18,
              "medium numerals: 11 x 18 cells");
static_assert(face_ok(g::kCaptionWidths, g::kCaptionOffsets, g::kCaptionChars, g::kCaptionBits, g::kCaptionHeight,
                      0) &&
                  g::kCaptionHeight == 7,
              "captions: 7 rows, at most 5 columns");

// The kerning table: two characters per pair, one adjustment per pair, each pulling in by at most one pixel (the
// tracking stays positive).
constexpr bool kerning_ok() {
  constexpr std::size_t kPairs = sizeof(g::kKern) / sizeof(g::kKern[0]);
  if (sizeof(g::kKernPairs) != 2 * kPairs + 1) return false;
  for (std::int8_t k : g::kKern) {
    if (k < -1 || k > 0) return false;
  }
  return g::kCaptionTracking >= 1 && g::kValueTracking >= 1;
}
static_assert(kerning_ok(), "caption kerning");
static_assert(bitmap_ok(g::kWordmarkBits, g::kWordmarkWidth, g::kWordmarkHeight) && g::kWordmarkWidth <= 125 &&
                  g::kWordmarkHeight <= 24,
              "wordmark");
static_assert(bitmap_ok(g::kBluetoothBits, g::kBluetoothWidth, g::kBluetoothHeight) &&
                  g::kBluetoothHeight == g::kCaptionHeight,
              "Bluetooth rune: the caption's cap height");
static_assert(bitmap_ok(g::kBoltBits, g::kBoltWidth, g::kBoltHeight) && g::kBoltHeight <= 8, "bolt");
static_assert(bitmap_ok(g::kHandBits, g::kHandWidth, g::kHandHeight) &&
                  bitmap_ok(g::kSparkleBits, g::kSparkleWidth, g::kSparkleHeight) &&
                  bitmap_ok(g::kSparkBits, g::kSparkWidth, g::kSparkHeight) &&
                  bitmap_ok(g::kShakeBits, g::kShakeWidth, g::kShakeHeight),
              "celebration pictures");

// The celebration's tables: frames in order, every item a known picture whose columns lie inside the design area
// (127 wide) and whose top row is on it (a hand rising into place may run off the bottom edge), and one frame per step.
constexpr bool celebration_ok() {
  constexpr std::size_t kItems = sizeof(g::kCelebrateItems) / sizeof(g::kCelebrateItems[0]);
  constexpr std::uint8_t kWidths[] = {g::kHandWidth, g::kSparkleWidth, g::kSparkWidth, g::kShakeWidth};
  if (count_of(g::kCelebrateFirst) != g::kCelebrateFrameCount + 1u || g::kCelebrateFirst[0] != 0) return false;
  for (std::size_t f = 0; f < g::kCelebrateFrameCount; ++f) {
    if (g::kCelebrateFirst[f + 1] < g::kCelebrateFirst[f]) return false;
  }
  if (g::kCelebrateFirst[g::kCelebrateFrameCount] != kItems) return false;
  for (std::size_t i = 0; i < kItems; ++i) {
    const std::uint8_t* item = g::kCelebrateItems[i];
    if (item[0] >= 4 || item[1] + kWidths[item[0]] > 127 || item[2] >= 63 || item[3] > 1) return false;
  }
  for (std::uint8_t frame : g::kCelebrateStepFrame) {
    if (frame >= g::kCelebrateFrameCount) return false;
  }
  return count_of(g::kCelebrateStepFrame) == kCelebrateSteps;
}
static_assert(celebration_ok(), "celebration frames");
static_assert(bitmap_ok(g::kCheckBits, g::kCheckWidth, g::kCheckHeight) && g::kCheckHeight <= 8, "check");

constexpr char upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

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
  Glyph found;
  if (find(face, upper(c), found) || find(face, '?', found)) return found;
  return Glyph{0, face.height, nullptr};
}

const int kCaptionTracking = g::kCaptionTracking;
const int kValueTracking = g::kValueTracking;

int kerning(char a, char b) {
  const char ua = upper(a);
  const char ub = upper(b);
  for (std::size_t i = 0; i < count_of(g::kKern); ++i) {
    if (g::kKernPairs[2 * i] == ua && g::kKernPairs[2 * i + 1] == ub) return g::kKern[i];
  }
  return 0;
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

const Glyph kHand{g::kHandWidth, g::kHandHeight, g::kHandBits};
const Glyph kSparkle{g::kSparkleWidth, g::kSparkleHeight, g::kSparkleBits};
const Glyph kSpark{g::kSparkWidth, g::kSparkHeight, g::kSparkBits};
const Glyph kShake{g::kShakeWidth, g::kShakeHeight, g::kShakeBits};

std::size_t celebrate_frame_of_step(std::size_t step) {
  constexpr std::size_t kSteps = count_of(g::kCelebrateStepFrame);
  return g::kCelebrateStepFrame[step < kSteps ? step : kSteps - 1];
}

std::size_t celebrate_item_count(std::size_t frame) {
  if (frame >= g::kCelebrateFrameCount) return 0;
  return static_cast<std::size_t>(g::kCelebrateFirst[frame + 1] - g::kCelebrateFirst[frame]);
}

Placement celebrate_item(std::size_t frame, std::size_t i) {
  const std::uint8_t* item = g::kCelebrateItems[g::kCelebrateFirst[frame] + i];
  const Glyph* const pictures[] = {&kHand, &kSparkle, &kSpark, &kShake};
  return Placement{pictures[item[0] < 4 ? item[0] : 0], item[1], item[2], item[3] != 0};
}

std::size_t celebrate_steps() { return count_of(g::kCelebrateStepFrame); }

}  // namespace xbike::font
