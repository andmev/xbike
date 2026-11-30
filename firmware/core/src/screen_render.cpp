#include "xbike/screen_render.h"

#include <algorithm>
#include <string_view>

#include "screen_draw.h"
#include "screen_font.h"

namespace xbike {

namespace {

// ---- Drawing primitives ---------------------------------------------------------------------------------------

// The lit pixels of `g`, top left at (x, y), as one fill per horizontal run; only its first `columns` columns
// (the boot mark's wipe).
void blit(Canvas& c, int x, int y, const font::Glyph& g, bool lit = true, int columns = 255) {
  if (g.bits == nullptr) return;
  const int w = std::min<int>(g.width, columns);
  for (int row = 0; row < g.height; ++row) {
    int col = 0;
    while (col < w) {
      if (!g.lit(col, row)) {
        ++col;
        continue;
      }
      int end = col + 1;
      while (end < w && g.lit(end, row)) ++end;
      c.fill({x + col, y + row, end - col, 1}, lit);
      col = end;
    }
  }
}

// The lit pixels of `g` mirrored left to right, top left at (x, y), one fill per horizontal run.
void blit_mirrored(Canvas& c, int x, int y, const font::Glyph& g) {
  if (g.bits == nullptr) return;
  for (int row = 0; row < g.height; ++row) {
    int col = 0;
    while (col < g.width) {
      if (!g.lit(g.width - 1 - col, row)) {
        ++col;
        continue;
      }
      int end = col + 1;
      while (end < g.width && g.lit(g.width - 1 - end, row)) ++end;
      c.fill({x + col, y + row, end - col, 1}, true);
      col = end;
    }
  }
}

// Every other lit pixel of `g` (a checkerboard in design coordinates): the same mark, lighter.
void blit_light(Canvas& c, int x, int y, const font::Glyph& g) {
  for (int row = 0; row < g.height; ++row) {
    for (int col = 0; col < g.width; ++col) {
      if (g.lit(col, row) && (x + col + y + row) % 2 == 0) c.fill({x + col, y + row, 1, 1}, true);
    }
  }
}

// A filled rectangle with its corners rounded (radius about 2.5 pixels).
void fill_rounded(Canvas& c, const Rect& r, bool lit) {
  constexpr int kInset[] = {2, 1};
  for (int i = 0; i < 2; ++i) {
    c.fill({r.x + kInset[i], r.y + i, r.w - 2 * kInset[i], 1}, lit);
    c.fill({r.x + kInset[i], r.y + r.h - 1 - i, r.w - 2 * kInset[i], 1}, lit);
  }
  c.fill({r.x, r.y + 2, r.w, r.h - 4}, lit);
}

// A one-pixel outline with its corners cut (soft), and a terminal nub on the right, centred.
void outline_battery(Canvas& c, const Rect& b, int nub_w, int nub_h) {
  c.fill({b.x + 1, b.y, b.w - 2, 1}, true);
  c.fill({b.x + 1, b.y + b.h - 1, b.w - 2, 1}, true);
  c.fill({b.x, b.y + 1, 1, b.h - 2}, true);
  c.fill({b.x + b.w - 1, b.y + 1, 1, b.h - 2}, true);
  c.fill({b.x + b.w, b.y + (b.h - nub_h) / 2, nub_w, nub_h}, true);
}

// ---- Text (the caption face: a tracking between characters and a few kerned pairs) ------------------------------

// From the left edge of `a` to the left edge of the character after it, `b`.
int advance(char a, char b, int tracking) {
  return font::glyph(font::kCaption, a).width + tracking + font::kerning(a, b);
}

int text_width(std::string_view s, int tracking = font::kCaptionTracking) {
  if (s.empty()) return 0;
  int w = 0;
  for (std::size_t i = 0; i + 1 < s.size(); ++i) w += advance(s[i], s[i + 1], tracking);
  return w + font::glyph(font::kCaption, s.back()).width;
}

// Labels and words take the caption tracking; values (digits, a version) the tighter value tracking, so they read
// as one word.
void draw_text(Canvas& c, int x, int y, std::string_view s, int tracking = font::kCaptionTracking) {
  for (std::size_t i = 0; i < s.size(); ++i) {
    blit(c, x, y, font::glyph(font::kCaption, s[i]));
    if (i + 1 < s.size()) x += advance(s[i], s[i + 1], tracking);
  }
}

// A one-line text buffer for numbers mixed with words; cut at its capacity (every Info value fits).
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

  static constexpr std::size_t kCapacity = 12;

 private:
  void push(char ch) {
    if (len_ < kCapacity) buf_[len_++] = ch;
  }
  char buf_[kCapacity] = {};
  std::size_t len_ = 0;
};

// The longest Info value built in a Line: "65535 MV".
static_assert(Line::kCapacity >= 8);

// ---- Numbers (typeface A's numerals, tabular) --------------------------------------------------------------------

constexpr int kNoValue = -1;

// Up to `cells` digits in fixed cells `advance` apart, so a digit never moves when its neighbours change.
// Right-aligned fields keep the units digit in place as the value grows (9 -> 10, 99 -> 100); a left-aligned
// field keeps the first digit under its caption.
struct NumberField {
  int x, top, cells, advance;
  const font::Face* face;
  bool left_aligned;

  int cell_width() const { return font::glyph(*face, '0').width; }
  Rect rect() const { return {x, top, (cells - 1) * advance + cell_width(), face->height}; }
};

// The characters `value` is drawn with: its digits, or "--" when it is kNoValue or has too many digits.
struct Digits {
  char text[4] = {};
  int count = 0;
};

Digits digits_of(int value, int cells) {
  int limit = 1;
  for (int i = 0; i < cells; ++i) limit *= 10;
  Digits d;
  if (value < 0 || value >= limit) {
    d.text[0] = d.text[1] = '-';
    d.count = 2;
    return d;
  }
  char reversed[4];
  do {
    reversed[d.count++] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value > 0);
  for (int i = 0; i < d.count; ++i) d.text[i] = reversed[d.count - 1 - i];
  return d;
}

// Draws the value; returns the right edge (exclusive) of its last digit.
int draw_number(Canvas& c, const NumberField& f, int value, bool lit = true) {
  const Digits d = digits_of(value, f.cells);
  const int first = f.left_aligned ? 0 : f.cells - d.count;
  for (int i = 0; i < d.count; ++i) blit(c, f.x + (first + i) * f.advance, f.top, font::glyph(*f.face, d.text[i]), lit);
  return f.x + (first + d.count - 1) * f.advance + f.cell_width();
}

// ---- Layout (pixels; one free column and row are left for the burn-in offset) ----------------------------------
//
// Typeface A's grid (docs/typography.md). tools/fw/type_preview.py composes the same screens from the same glyph
// tables, and its option A is checked against the golden images pixel for pixel (tools/fw/tests/test_type_preview.py).
//
// Margins 2 px: content from column 2 to before column 125. The caption band, rows 1..7, holds the caption at the
// left margin and the status marks on the same cap height at the right. The body stands on one baseline, row 61
// (exclusive), two rows above the design area's edge so the prompt's block fits under it: the level, large, at the
// left margin; cadence over power, medium, at the right, sharing the level's top and its baseline; their units in
// one column, each on its number's baseline.

// The glyph sizes this grid is drawn for (screen_font.cpp checks the generated tables against them).
constexpr int kLargeWidth = 22, kLargeHeight = 42;
constexpr int kMediumWidth = 11, kMediumHeight = 18;
constexpr int kCapHeight = 7;

constexpr int kLeft = 2;     // left margin
constexpr int kRight = 125;  // right margin: content ends before this column (two free columns, as at the left)
constexpr int kCaptionY = 1;
constexpr int kBaseline = 61;  // the body's bottom edge (exclusive)

constexpr int kLargeAdvance = kLargeWidth + 3;    // digit gap about half the stem
constexpr int kMediumAdvance = kMediumWidth + 2;
constexpr int kUnitGap = 3;                       // a number's right edge to its unit
constexpr int kLevelTop = kBaseline - kLargeHeight;  // 19
constexpr int kPowerTop = kBaseline - kMediumHeight;  // 43

// The unit column: wide enough for the widest unit, "SAFE" (26 px), ending at the right margin; the numbers are
// right-aligned to kUnitGap before it.
constexpr int kUnitX = 99;
constexpr int kMetricRight = kUnitX - kUnitGap;
constexpr int kMetricX = kMetricRight - (2 * kMediumAdvance + kMediumWidth);  // 59

const NumberField kLevelField{kLeft, kLevelTop, 2, kLargeAdvance, &font::kLarge, true};
const NumberField kCadenceField{kMetricX, kLevelTop, 3, kMediumAdvance, &font::kMedium, false};
const NumberField kPowerField{kMetricX, kPowerTop, 3, kMediumAdvance, &font::kMedium, false};

// Status marks, right-aligned in the caption band on the cap height: [rune] [bolt] [battery].
constexpr Rect kStripBattery{kRight - 1 - 12, kCaptionY, 12, kCapHeight};  // 112..123; the nub is column 124
constexpr int kMarkGap = 3;  // battery to the mark left of it
constexpr int kBoltGap = 2;  // bolt to the rune
constexpr std::string_view kConnected = "CONNECTED";
constexpr int kCheckGap = 3;
constexpr int kCheckY = kCaptionY + kCapHeight - 5;  // the check (5 rows) on the caption's baseline
// The confirmation's word is drawn only when it clears the caption by at least this many columns (a word space).
constexpr int kConfirmClearance = 6;

// LEVEL? and CHECK LEVEL: the level, dark, on a lit rounded block around it, rows 16..62.
constexpr int kBlockPadX = 2, kBlockTop = kLevelTop - 3, kBlockBottom = kBaseline + 2;

// LOW BATTERY: the percent in the large numerals at the level's place, "%" on the baseline after it, an empty
// battery right-aligned and centred on the numerals.
const NumberField kPercentField{kLeft, kLevelTop, 3, kLargeAdvance, &font::kLarge, true};
constexpr Rect kEmptyBattery{kRight - 2 - 28, kLevelTop + (kLargeHeight - 14) / 2, 28, 14};

// INFO: four lines of a label and a value on a 12-row pitch ending on the baseline; the values in one column a
// word space after the widest label. The countdown in the large numerals, alone. "UPDATE IN" has one digit: a
// countdown above 9 (not planned: it counts down from 5) is drawn as 9.
constexpr int kInfoPitch = 12;
constexpr int kInfoValueGap = 5;
constexpr unsigned kMaxCountdownShown = 9;


// ---- Helpers on the view ---------------------------------------------------------------------------------------

constexpr int kMaxLevel = 16;
constexpr int kMaxPercent = 100;

int level_value(const UiView& v) { return (v.level >= 1 && v.level <= kMaxLevel) ? v.level : kNoValue; }

int battery_percent(const UiView& v) { return std::min<int>(v.battery_percent, kMaxPercent); }

// DECISION: at most 15 characters, the field's length when NUL-terminated. Fifteen of the widest caption glyphs
// (5 px, 1 px apart) end at column 121, inside the right margin; the 16th character of an unterminated field is not
// drawn (it would reach the column kept free for the burn-in offset).
std::string_view fw_version(const UiView& v) {
  const auto last = v.fw_version.end() - 1;
  const auto end = std::find(v.fw_version.begin(), last, '\0');
  return {v.fw_version.data(), static_cast<std::size_t>(end - v.fw_version.begin())};
}

// A unit after a number, on its baseline.
void draw_unit(Canvas& c, const NumberField& f, std::string_view unit) {
  draw_text(c, kUnitX, f.top + f.face->height - font::kCaption.height, unit);
}

// ---- Screens ---------------------------------------------------------------------------------------------------

void draw_caption(Canvas& c, std::string_view caption) { draw_text(c, kLeft, kCaptionY, caption); }

// The status marks, or for a moment after a Watch subscribed the "connected" confirmation in their place: first
// the check, then the check and the word.
void draw_status(Canvas& c, const UiView& v, std::string_view caption) {
  if (v.connected_step > 0) {
    const int word_x = kRight - text_width(kConnected);
    const int check_x = word_x - kCheckGap - font::kCheck.width;
    // DECISION: the word only where it clears the caption by a word space ("LEVEL", "LEVEL?"); after a longer
    // caption ("CHECK LEVEL") the check alone, at the right margin. Where the word fits, the check stands at its
    // place from the first step, so it does not move when the word appears.
    if (kLeft + text_width(caption) + kConfirmClearance <= check_x) {
      blit(c, check_x, kCheckY, font::kCheck);
      if (v.connected_step >= kConnectedSteps) draw_text(c, word_x, kCaptionY, kConnected);
    } else {
      blit(c, kRight - font::kCheck.width, kCheckY, font::kCheck);
    }
    return;
  }
  outline_battery(c, kStripBattery, 1, 3);
  const int inner = kStripBattery.w - 4;
  c.fill({kStripBattery.x + 2, kStripBattery.y + 2, (inner * battery_percent(v) + 50) / 100, kStripBattery.h - 4},
         true);
  int x = kStripBattery.x - kMarkGap;
  if (v.charging) {
    x -= font::kBolt.width;
    blit(c, x, kCaptionY, font::kBolt);
    x -= kBoltGap;
  }
  x -= font::kBluetooth.width;
  // Connected: the rune; not connected: the same rune, lighter.
  if (v.ble_connected) {
    blit(c, x, kCaptionY, font::kBluetooth);
  } else {
    blit_light(c, x, kCaptionY, font::kBluetooth);
  }
}

void draw_metrics(Canvas& c, const UiView& v) {
  draw_number(c, kCadenceField, v.cadence_rpm);
  draw_unit(c, kCadenceField, "RPM");
  // Safe mode: no power, and "SAFE" where its unit would be.
  draw_number(c, kPowerField, (v.power_valid && !v.safe_mode) ? v.power_w : kNoValue);
  draw_unit(c, kPowerField, v.safe_mode ? "SAFE" : "W");
}

// The ride screen and the two prompts that ask the rider to confirm the level share one picture: only the caption
// changes, and on a prompt the level is dark on a lit block.
void draw_ride(Canvas& c, const UiView& v, std::string_view caption, bool ask) {
  draw_caption(c, caption);
  draw_status(c, v, caption);
  const int level = level_value(v);
  if (ask) {
    const int digits = digits_of(level, kLevelField.cells).count;
    const int width = (digits - 1) * kLevelField.advance + kLevelField.cell_width();
    fill_rounded(c, {kLevelField.x - kBlockPadX, kBlockTop, width + 2 * kBlockPadX, kBlockBottom - kBlockTop}, true);
  }
  draw_number(c, kLevelField, level, !ask);
  draw_metrics(c, v);
}

void draw_low_battery(Canvas& c, const UiView& v) {
  draw_caption(c, "LOW BATTERY");
  const int end = draw_number(c, kPercentField, battery_percent(v));
  draw_text(c, end + kUnitGap, kBaseline - font::kCaption.height, "%");
  outline_battery(c, kEmptyBattery, 2, 6);
}

void draw_info(Canvas& c, const UiView& v) {
  if (v.bootloader_countdown_s > 0) {
    // DECISION: the countdown is large and alone; the rider reads it while holding both buttons.
    draw_caption(c, "UPDATE IN");
    const unsigned seconds = std::min<unsigned>(v.bootloader_countdown_s, kMaxCountdownShown);
    draw_number(c, kLevelField, static_cast<int>(seconds));
    return;
  }
  draw_caption(c, "INFO");
  constexpr std::string_view kLabels[] = {"FW", "BAT", "RST", "ADDR"};
  constexpr int kLines = 4;
  Line battery, reset, address;
  battery.add_decimal(v.battery_mv).add(" MV");
  reset.add_decimal(v.reset_reason);
  address.add_hex4(v.address_tail);
  const std::string_view values[kLines] = {fw_version(v), battery.view(), reset.view(), address.view()};
  int value_x = 0;
  for (std::string_view label : kLabels) value_x = std::max(value_x, text_width(label));
  value_x += kLeft + kInfoValueGap;
  for (int k = 0; k < kLines; ++k) {
    const int top = kBaseline - kCapHeight - kInfoPitch * (kLines - 1 - k);
    draw_text(c, kLeft, top, kLabels[k]);
    draw_text(c, value_x, top, values[k], font::kValueTracking);
  }
}

// The boot mark: the wordmark centred, wiped in from the left over kBootSteps frames. Vertically its x-height band
// (the lower 14 of its 20 rows) is centred: the optical centre, and the mark then lies in pages 2..4 at either
// offset.
constexpr int kWordmarkTop = 19;

void draw_boot(Canvas& c, const UiView& v) {
  const font::Glyph& mark = font::kWordmark;
  const int step = std::min<int>(v.boot_step, kBootSteps - 1) + 1;
  blit(c, (kDesignArea.w - mark.width) / 2, kWordmarkTop, mark, true, mark.width * step / kBootSteps);
}

// The celebration: the picture of this step (two raised hands, the marks around them), composed by the generator.
// No words (wording is the owner's decision). A step beyond the last shows the last picture. A hand rising into
// place runs off the bottom of the design area: its rows below it are not drawn, so the burn-in offset never shows
// more of it.
void draw_celebrate(Canvas& c, const UiView& v) {
  const std::size_t frame = font::celebrate_frame_of_step(v.celebrate_step);
  for (std::size_t i = 0; i < font::celebrate_item_count(frame); ++i) {
    const font::Placement p = font::celebrate_item(frame, i);
    font::Glyph g = *p.glyph;
    g.height = static_cast<std::uint8_t>(std::clamp(kDesignArea.h - p.y, 0, static_cast<int>(g.height)));
    if (p.mirrored) {
      blit_mirrored(c, p.x, p.y, g);
    } else {
      blit(c, p.x, p.y, g);
    }
  }
}

}  // namespace

int clamped_shift(std::uint8_t shift) { return std::min<int>(shift, kMaxShift); }

Rect part_rect(Part p) {
  switch (p) {
    // "LOW BATTERY" and "CHECK LEVEL" are the widest captions.
    case Part::Caption: return {kLeft, kCaptionY, text_width("LOW BATTERY"), kCapHeight};
    case Part::Status: {
      // The marks, or the confirmation: its check and word reach furthest left (after "LEVEL" and "LEVEL?").
      const int left = kRight - text_width(kConnected) - kCheckGap - font::kCheck.width;
      return {left, kCaptionY, kRight - left, kCapHeight};
    }
    case Part::Level: return kLevelField.rect();
    case Part::Cadence: return kCadenceField.rect();
    case Part::CadenceUnit:
      return {kUnitX, kCadenceField.top + kMediumHeight - kCapHeight, kRight - kUnitX, kCapHeight};
    case Part::Power: return kPowerField.rect();
    case Part::PowerUnit:
    case Part::kCount:
    default: return {kUnitX, kPowerField.top + kMediumHeight - kCapHeight, kRight - kUnitX, kCapHeight};
  }
}

void draw_value(Canvas& c, Part p, int value) {
  switch (p) {
    case Part::Level: draw_number(c, kLevelField, value >= 1 && value <= kMaxLevel ? value : kNoValue); break;
    case Part::Cadence: draw_number(c, kCadenceField, value); break;
    case Part::Power: draw_number(c, kPowerField, value); break;
    default: break;
  }
}

void draw_screen(const UiView& view, Canvas& c) {
  switch (view.screen) {
    case UiScreen::Ride: draw_ride(c, view, "LEVEL", false); break;
    case UiScreen::LevelPrompt: draw_ride(c, view, "LEVEL?", true); break;
    case UiScreen::CheckLevel: draw_ride(c, view, "CHECK LEVEL", true); break;
    case UiScreen::LowBattery: draw_low_battery(c, view); break;
    case UiScreen::Info: draw_info(c, view); break;
    case UiScreen::Boot: draw_boot(c, view); break;
    case UiScreen::Celebrate: draw_celebrate(c, view); break;
    case UiScreen::Off:
    default: break;  // Off, or a value outside the enum: all dark
  }
}

void render(const UiView& view, Framebuffer& fb) {
  fb.fill(0);
  Canvas c(fb, clamped_shift(view.shift_x), clamped_shift(view.shift_y));
  draw_screen(view, c);
}

}  // namespace xbike
