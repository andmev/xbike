#include "xbike/screen_render.h"

#include <algorithm>
#include <string_view>

#include "screen_font.h"

namespace xbike {

namespace {

// ---- Drawing primitives ---------------------------------------------------------------------------------------

struct Rect {
  int x, y, w, h;
};

// The framebuffer seen through the burn-in offset. `fill` is the only function that writes pixels and holds the
// only bounds check, so everything above it may draw partly or wholly off the panel.
class Canvas {
 public:
  Canvas(Framebuffer& fb, int dx, int dy) : fb_(fb), dx_(dx), dy_(dy) {}

  void fill(const Rect& r, bool lit) {
    const int x0 = std::max(r.x + dx_, 0);
    const int y0 = std::max(r.y + dy_, 0);
    const int x1 = std::min(r.x + dx_ + r.w, kDisplayWidth);
    const int y1 = std::min(r.y + dy_ + r.h, kDisplayHeight);
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        std::uint8_t& byte = fb_[static_cast<std::size_t>(y * kBytesPerRow + x / 8)];
        const auto mask = static_cast<std::uint8_t>(0x80u >> (x % 8));
        byte = static_cast<std::uint8_t>(lit ? (byte | mask) : (byte & ~mask));
        ++writes_;
      }
    }
  }

  std::uint32_t writes() const { return writes_; }

 private:
  static constexpr int kBytesPerRow = kDisplayWidth / 8;
  Framebuffer& fb_;
  int dx_;
  int dy_;
  std::uint32_t writes_ = 0;
};

// Every lit bit of `b` as a `scale` x `scale` block, top left at (x, y).
void blit(Canvas& c, int x, int y, const font::Bitmap& b, int scale, bool lit) {
  for (int row = 0; row < b.height; ++row) {
    for (int col = 0; col < b.width; ++col) {
      if ((b.rows[static_cast<std::size_t>(row)] >> (b.width - 1 - col)) & 1u) {
        c.fill({x + col * scale, y + row * scale, scale, scale}, lit);
      }
    }
  }
}

// ---- Text (5 x 7 glyphs, integer scale) -----------------------------------------------------------------------

constexpr int kGlyphGap = 1;  // empty columns between glyphs, before scaling

int text_width(std::string_view s, int scale) {
  int w = 0;
  for (char ch : s) w += (font::glyph(ch).width + kGlyphGap) * scale;
  return s.empty() ? 0 : w - kGlyphGap * scale;
}

void draw_text(Canvas& c, int x, int y, std::string_view s, int scale, bool lit = true) {
  for (char ch : s) {
    const font::Bitmap& b = font::glyph(ch);
    blit(c, x, y, b, scale, lit);
    x += (b.width + kGlyphGap) * scale;
  }
}

// A one-line text buffer for numbers mixed with words; silently cut at its capacity.
class Line {
 public:
  Line& add(std::string_view s) {
    for (char ch : s) push(ch);
    return *this;
  }
  Line& add_decimal(unsigned v) {
    char digits[10];
    int n = 0;
    do {
      digits[n++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v > 0);
    while (n > 0) push(digits[--n]);
    return *this;
  }
  Line& add_hex4(unsigned v) {
    for (int shift = 12; shift >= 0; shift -= 4) push("0123456789ABCDEF"[(v >> shift) & 0xFu]);
    return *this;
  }
  std::string_view view() const { return {buf_, len_}; }

 private:
  void push(char ch) {
    if (len_ < sizeof(buf_)) buf_[len_++] = ch;
  }
  char buf_[24] = {};
  std::size_t len_ = 0;
};

// ---- Seven-segment numbers --------------------------------------------------------------------------------------

struct SegmentFont {
  int width, height, stroke, gap;  // gap: empty columns between two digits
};

void draw_segments(Canvas& c, int x, int y, const SegmentFont& f, std::uint8_t segments, bool lit) {
  const int mid = (f.height - f.stroke) / 2;  // top row of the middle bar
  const int right = x + f.width - f.stroke;
  const Rect bars[7] = {
      {x, y, f.width, f.stroke},                         // a
      {right, y, f.stroke, mid + f.stroke},              // b
      {right, y + mid, f.stroke, f.height - mid},        // c
      {x, y + f.height - f.stroke, f.width, f.stroke},  // d
      {x, y + mid, f.stroke, f.height - mid},            // e
      {x, y, f.stroke, mid + f.stroke},                  // f
      {x, y + mid, f.width, f.stroke},                   // g
  };
  for (int i = 0; i < 7; ++i) {
    if ((segments >> i) & 1u) c.fill(bars[i], lit);
  }
}

// A right-aligned number of up to `cells` digits whose last digit ends before column `right`, so digits stay put
// as the value changes (9 -> 10, 99 -> 100).
struct NumberField {
  int right, top, cells;
  SegmentFont font;

  constexpr int bottom() const { return top + font.height; }
  constexpr int cell_x(int from_right) const { return right - (from_right + 1) * font.width - from_right * font.gap; }
};

constexpr int kNoValue = -1;

// `value`, or "--" in the two rightmost cells when it is kNoValue or has more digits than the field.
void draw_number(Canvas& c, const NumberField& f, int value, bool lit = true) {
  int limit = 1;
  for (int i = 0; i < f.cells; ++i) limit *= 10;
  if (value < 0 || value >= limit) {
    for (int cell = 0; cell < 2; ++cell) draw_segments(c, f.cell_x(cell), f.top, f.font, font::kSegmentDash, lit);
    return;
  }
  int cell = 0;
  do {
    draw_segments(c, f.cell_x(cell++), f.top, f.font, font::digit_segments(value % 10), lit);
    value /= 10;
  } while (value > 0);
}

// ---- Battery symbol ------------------------------------------------------------------------------------------------

struct BatteryIcon {
  Rect body;
  int border;
  Rect nub;  // relative to the body's top right corner
};

// Outline with a terminal nub; inside, one pixel clear of the outline, a bar `percent` (0..100) of the width.
void draw_battery(Canvas& c, const BatteryIcon& icon, int percent) {
  const Rect& b = icon.body;
  const int t = icon.border;
  c.fill({b.x, b.y, b.w, t}, true);
  c.fill({b.x, b.y + b.h - t, b.w, t}, true);
  c.fill({b.x, b.y, t, b.h}, true);
  c.fill({b.x + b.w - t, b.y, t, b.h}, true);
  c.fill({b.x + b.w + icon.nub.x, b.y + icon.nub.y, icon.nub.w, icon.nub.h}, true);
  const int inset = t + 1;
  const int inner_w = b.w - 2 * inset;
  c.fill({b.x + inset, b.y + inset, (inner_w * percent + 50) / 100, b.h - 2 * inset}, true);
}

// ---- Layout (pixels; the picture keeps one free column and row for the burn-in offset) ----------------------

constexpr int kMaxShift = 1;
constexpr int kDesignWidth = kDisplayWidth - kMaxShift;  // columns 0..126 hold the picture
constexpr int kSmall = 1;                                // text scales
constexpr int kLarge = 2;

constexpr SegmentFont kBigDigits{26, 40, 6, 5};
constexpr SegmentFont kMediumDigits{11, 18, 3, 3};

// Status strip, rows 0..8: Bluetooth at the left, battery at the right.
constexpr int kBluetoothX = 3;
constexpr int kNotConnectedX = 10, kNotConnectedY = 1;
constexpr int kBoltX = 102;
constexpr BatteryIcon kStripBattery{{109, 0, 16, 9}, 1, {0, 2, 2, 5}};

// Ride and LevelPrompt: the level block at the left, cadence and power at the right.
constexpr Rect kLevelBlock{0, 10, 62, 53};  // lit behind the prompt
constexpr int kLevelCaptionX = 3, kLevelCaptionY = 12;
constexpr NumberField kLevelField{60, 21, 2, kBigDigits};
constexpr NumberField kCadenceField{106, 21, 3, kMediumDigits};
constexpr NumberField kPowerField{106, 43, 3, kMediumDigits};
constexpr int kUnitX = 110;

// Message screens: a line of large text at the top.
constexpr int kMessageY = 2;
constexpr NumberField kCheckLevelField{(kDesignWidth + 2 * kBigDigits.width + kBigDigits.gap) / 2, 21, 2, kBigDigits};
constexpr BatteryIcon kEmptyBattery{{8, 25, 50, 30}, 3, {0, 9, 5, 12}};
constexpr NumberField kLowPercentField{108, 31, 3, kMediumDigits};
constexpr int kPercentSignX = kLowPercentField.right + 3;

// Info: four lines of small text; the countdown replaces the last one in large text.
constexpr int kInfoLineY[4] = {2, 14, 26, 38};

// ---- Helpers on the view ---------------------------------------------------------------------------------------

constexpr int kMaxLevel = 16;
constexpr int kMaxPercent = 100;

int level_value(const UiView& v) { return (v.level >= 1 && v.level <= kMaxLevel) ? v.level : kNoValue; }

int battery_percent(const UiView& v) { return std::min<int>(v.battery_percent, kMaxPercent); }

std::string_view fw_version(const UiView& v) {
  const auto end = std::find(v.fw_version.begin(), v.fw_version.end(), '\0');
  return {v.fw_version.data(), static_cast<std::size_t>(end - v.fw_version.begin())};
}

// Text whose bottom row lines up with the bottom of a number field.
void draw_unit(Canvas& c, const NumberField& f, std::string_view unit, int scale) {
  draw_text(c, kUnitX, f.bottom() - font::kGlyphHeight * scale, unit, scale);
}

void draw_centered(Canvas& c, int y, std::string_view s, int scale) {
  draw_text(c, (kDesignWidth - text_width(s, scale)) / 2, y, s, scale);
}

// ---- Screens ---------------------------------------------------------------------------------------------------

void draw_status_strip(Canvas& c, const UiView& v) {
  blit(c, kBluetoothX, 0, font::kBluetooth, kSmall, true);
  if (!v.ble_connected) blit(c, kNotConnectedX, kNotConnectedY, font::kCross, kSmall, true);
  if (v.charging) blit(c, kBoltX, 0, font::kBolt, kSmall, true);
  draw_battery(c, kStripBattery, battery_percent(v));
}

// The level with its caption; `inverted` draws it dark on a lit block.
void draw_level_block(Canvas& c, const UiView& v, std::string_view caption, bool inverted) {
  if (inverted) c.fill(kLevelBlock, true);
  draw_text(c, kLevelCaptionX, kLevelCaptionY, caption, kSmall, !inverted);
  draw_number(c, kLevelField, level_value(v), !inverted);
}

void draw_metrics(Canvas& c, const UiView& v) {
  draw_number(c, kCadenceField, v.cadence_rpm);
  draw_unit(c, kCadenceField, "RPM", kSmall);
  if (v.safe_mode) {
    constexpr std::string_view kSafe = "SAFE";
    draw_text(c, kDesignWidth - text_width(kSafe, kLarge), kPowerField.bottom() - font::kGlyphHeight * kLarge,
              kSafe, kLarge);
    return;
  }
  draw_number(c, kPowerField, v.power_valid ? v.power_w : kNoValue);
  draw_unit(c, kPowerField, "W", kSmall);
}

void draw_ride(Canvas& c, const UiView& v) {
  draw_status_strip(c, v);
  draw_level_block(c, v, "LEVEL", false);
  draw_metrics(c, v);
}

void draw_level_prompt(Canvas& c, const UiView& v) {
  draw_status_strip(c, v);
  draw_level_block(c, v, "LEVEL?", true);
  draw_metrics(c, v);
}

void draw_check_level(Canvas& c, const UiView& v) {
  draw_centered(c, kMessageY, "CHECK LEVEL", kLarge);
  draw_number(c, kCheckLevelField, level_value(v));
}

void draw_low_battery(Canvas& c, const UiView& v) {
  draw_centered(c, kMessageY, "LOW BATTERY", kLarge);
  draw_battery(c, kEmptyBattery, 0);
  draw_number(c, kLowPercentField, battery_percent(v));
  draw_text(c, kPercentSignX, kLowPercentField.bottom() - font::kGlyphHeight * kLarge, "%", kLarge);
}

void draw_info(Canvas& c, const UiView& v) {
  draw_text(c, 0, kInfoLineY[0], Line().add("FW ").add(fw_version(v)).view(), kSmall);
  draw_text(c, 0, kInfoLineY[1], Line().add("BAT ").add_decimal(v.battery_mv).add(" MV").view(), kSmall);
  draw_text(c, 0, kInfoLineY[2], Line().add("RST ").add_decimal(v.reset_reason).view(), kSmall);
  if (v.bootloader_countdown_s > 0) {
    // DECISION: the countdown is large; the rider reads it while holding both buttons.
    draw_text(c, 0, kInfoLineY[3], Line().add("UPDATE IN ").add_decimal(v.bootloader_countdown_s).view(), kLarge);
  } else {
    draw_text(c, 0, kInfoLineY[3], Line().add("ADDR ").add_hex4(v.address_tail).view(), kSmall);
  }
}

}  // namespace

std::uint32_t render(const UiView& view, Framebuffer& fb) {
  fb.fill(0);
  Canvas c(fb, std::min<int>(view.shift_x, kMaxShift), std::min<int>(view.shift_y, kMaxShift));
  switch (view.screen) {
    case UiScreen::Ride: draw_ride(c, view); break;
    case UiScreen::LevelPrompt: draw_level_prompt(c, view); break;
    case UiScreen::CheckLevel: draw_check_level(c, view); break;
    case UiScreen::LowBattery: draw_low_battery(c, view); break;
    case UiScreen::Info: draw_info(c, view); break;
    case UiScreen::Off:
    default: break;  // Off, or a value outside the enum: all dark
  }
  return c.writes();
}

}  // namespace xbike
