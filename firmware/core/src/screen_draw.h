#pragma once
// screen_render's drawing step on any Canvas (private to the core library; the tests draw on a counting Canvas).
#include "canvas.h"
#include "xbike/ui_view.h"

namespace xbike {

// The burn-in offset `render` gives the Canvas for a view: each shift clamped to 0..kMaxShift.
inline constexpr int kMaxShift = 1;
int clamped_shift(std::uint8_t shift);

// Draws `view` on `c` without clearing it first.
void draw_screen(const UiView& view, Canvas& c);

}  // namespace xbike
