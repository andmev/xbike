#pragma once
// screen_render's drawing step on any Canvas (private to the core library; the tests draw on a counting Canvas),
// and the layout the property tests check.
#include "canvas.h"
#include "xbike/ui_view.h"

namespace xbike {

// The burn-in offset `render` gives the Canvas for a view: each shift clamped to 0..kMaxShift.
inline constexpr int kMaxShift = 1;
int clamped_shift(std::uint8_t shift);

// Draws `view` on `c` without clearing it first.
void draw_screen(const UiView& view, Canvas& c);

// ---- Layout (design coordinates: before the burn-in offset) ----------------------------------------------------

// Everything is drawn inside this area, so the offset never pushes a pixel off the panel.
inline constexpr Rect kDesignArea{0, 0, kDisplayWidth - kMaxShift, kDisplayHeight - kMaxShift};

// The parts of the ride screen. Each part's pixels stay inside its own rectangle, whatever its value; the
// rectangles do not overlap.
enum class Part : std::uint8_t { Caption, Status, Level, Cadence, CadenceUnit, Power, PowerUnit, kCount };
Rect part_rect(Part p);

// A value drawn alone, as on the ride screen: Level 1..16, Cadence and Power 0..999; anything else as "--".
void draw_value(Canvas& c, Part p, int value);

}  // namespace xbike
