#include "xbike/screen_render.h"

#include <algorithm>
#include <string_view>
#include <tuple>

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

// ---- Text (the caption face, one column between letters) -------------------------------------------------------

constexpr int kTracking = 1;

int text_width(std::string_view s) {
  int w = 0;
  for (char ch : s) w += font::glyph(font::kCaption, ch).width + kTracking;
  return s.empty() ? 0 : w - kTracking;
}

void draw_text(Canvas& c, int x, int y, std::string_view s, bool lit = true) {
  for (char ch : s) {
    const font::Glyph g = font::glyph(font::kCaption, ch);
    blit(c, x, y, g, lit);
    x += g.width + kTracking;
  }
}

// A one-line text buffer for numbers mixed with words; cut at its capacity (the Info lines fit, see below).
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

  static constexpr std::size_t kCapacity = 24;

 private:
  void push(char ch) {
    if (len_ < kCapacity) buf_[len_++] = ch;
  }
  char buf_[kCapacity] = {};
  std::size_t len_ = 0;
};

// The longest Info line is "FW " and a version that fills the whole field.
static_assert(Line::kCapacity >= 3 + std::tuple_size<decltype(UiView::fw_version)>::value);

// ---- Numbers (the rounded numerals, tabular) ---------------------------------------------------------------------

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
// A grid of two bands. The caption band (rows 2..6, page 0 at either offset) holds the caption at the left
// margin and the status marks at the right. The body (rows 16..54) holds the values: the level, large, at the
// left margin, under its caption; cadence over power at the right, medium, their units after them on the same
// baseline. The medium numbers sit inside two pages each at either vertical offset (rows 16..31, 40..55), so a
// change of cadence or power rewrites at most two pages of the panel.

constexpr int kLeft = 2;    // left margin
constexpr int kRight = 125;  // right margin: content ends before this column (two free columns, as at the left)
constexpr int kCaptionY = 2;
constexpr int kBodyTop = 16;
constexpr int kBaseline = 55;  // the body's bottom edge (exclusive)

constexpr int kLargeAdvance = 25;  // 22 + 3
constexpr int kMediumAdvance = 12;  // 10 + 2
constexpr int kUnitGap = 3;

const NumberField kLevelField{kLeft, kBodyTop, 2, kLargeAdvance, &font::kLarge, true};
constexpr int kMetricRight = 107;  // right edge (exclusive) of cadence and power
const NumberField kCadenceField{kMetricRight - 2 * kMediumAdvance - 10, kBodyTop, 3, kMediumAdvance, &font::kMedium,
                                false};
const NumberField kPowerField{kMetricRight - 2 * kMediumAdvance - 10, kBaseline - 15, 3, kMediumAdvance,
                              &font::kMedium, false};
constexpr int kUnitX = kMetricRight + kUnitGap;

// Status marks, right-aligned in the caption band: [rune] [bolt] [battery].
constexpr Rect kStripBattery{112, 1, 12, 6};  // the nub is column 124
constexpr int kBoltX = 106;
constexpr int kRuneX = 105, kRuneChargingX = 99;
constexpr std::string_view kConnected = "CONNECTED";
constexpr int kCheckGap = 3;

// LEVEL? and CHECK LEVEL: the level, dark, on a lit rounded block around it.
constexpr int kBlockPadX = 2, kBlockTop = kBodyTop - 3, kBlockBottom = kBaseline + 3;

// LOW BATTERY: the percent in the large numerals at the level's place, an empty battery at the right.
const NumberField kPercentField{kLeft, kBodyTop, 3, kLargeAdvance, &font::kLarge, true};
constexpr Rect kEmptyBattery{93, 28, 28, 14};

// INFO: four lines of captions on the body's grid; the countdown in the large numerals, alone. "UPDATE IN" has
// one digit: a countdown above 9 (not planned: it counts down from 5) is drawn as 9.
constexpr int kInfoLineY[4] = {kBodyTop, kBodyTop + 10, kBodyTop + 20, kBodyTop + 30};
constexpr unsigned kMaxCountdownShown = 9;


// ---- Helpers on the view ---------------------------------------------------------------------------------------

constexpr int kMaxLevel = 16;
constexpr int kMaxPercent = 100;

int level_value(const UiView& v) { return (v.level >= 1 && v.level <= kMaxLevel) ? v.level : kNoValue; }

int battery_percent(const UiView& v) { return std::min<int>(v.battery_percent, kMaxPercent); }

std::string_view fw_version(const UiView& v) {
  const auto end = std::find(v.fw_version.begin(), v.fw_version.end(), '\0');
  return {v.fw_version.data(), static_cast<std::size_t>(end - v.fw_version.begin())};
}

// A unit after a number, on its baseline.
void draw_unit(Canvas& c, const NumberField& f, std::string_view unit) {
  draw_text(c, kUnitX, f.top + f.face->height - font::kCaption.height, unit);
}

// ---- Screens ---------------------------------------------------------------------------------------------------

void draw_caption(Canvas& c, std::string_view caption) { draw_text(c, kLeft, kCaptionY, caption); }

// The status marks, or for a moment after a Watch subscribed the "connected" confirmation in their place: first
// the check alone, then the check and the word.
void draw_status(Canvas& c, const UiView& v) {
  if (v.connected_step > 0) {
    const int word_x = kRight - text_width(kConnected);
    blit(c, word_x - kCheckGap - font::kCheck.width, kCaptionY, font::kCheck);
    if (v.connected_step >= kConnectedSteps) draw_text(c, word_x, kCaptionY, kConnected);
    return;
  }
  const int rune_x = v.charging ? kRuneChargingX : kRuneX;
  // Connected: the rune; not connected: the same rune, lighter.
  if (v.ble_connected) {
    blit(c, rune_x, 0, font::kBluetooth);
  } else {
    blit_light(c, rune_x, 0, font::kBluetooth);
  }
  if (v.charging) blit(c, kBoltX, 0, font::kBolt);
  outline_battery(c, kStripBattery, 1, 2);
  const int inner = kStripBattery.w - 4;
  c.fill({kStripBattery.x + 2, kStripBattery.y + 2, (inner * battery_percent(v) + 50) / 100, kStripBattery.h - 4},
         true);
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
  draw_status(c, v);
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
  draw_text(c, kLeft, kInfoLineY[0], Line().add("FW ").add(fw_version(v)).view());
  draw_text(c, kLeft, kInfoLineY[1], Line().add("BAT ").add_decimal(v.battery_mv).add(" MV").view());
  draw_text(c, kLeft, kInfoLineY[2], Line().add("RST ").add_decimal(v.reset_reason).view());
  draw_text(c, kLeft, kInfoLineY[3], Line().add("ADDR ").add_hex4(v.address_tail).view());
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
    case Part::Caption: return {kLeft, kCaptionY, 45, font::kCaption.height};  // "LOW BATTERY" is the widest
    case Part::Status: {
      const int left = kRight - text_width(kConnected) - kCheckGap - font::kCheck.width;
      return {left, 0, kRight - left, 8};
    }
    case Part::Level: return kLevelField.rect();
    case Part::Cadence: return kCadenceField.rect();
    case Part::CadenceUnit: return {kUnitX, kCadenceField.top + 10, kRight - kUnitX, font::kCaption.height};
    case Part::Power: return kPowerField.rect();
    case Part::PowerUnit:
    case Part::kCount:
    default: return {kUnitX, kPowerField.top + 10, kRight - kUnitX, font::kCaption.height};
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
