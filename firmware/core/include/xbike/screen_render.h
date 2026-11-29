#pragma once
// Draws a `UiView` into the one-bit framebuffer: the pixels of every screen of architecture 3.4.1 and 5.4.
// Pure: the picture depends on the view alone. Never writes outside the buffer, whatever the view holds.
#include <cstdint>

#include "xbike/ui_view.h"

namespace xbike {

// Clears `fb`, then draws `view` moved by its burn-in offset (each offset clamped to 0..1). Values that cannot
// be shown are drawn as "--" (a level outside 1..16, a number with too many digits) or clamped (a battery
// percent above 100). Returns the number of pixel writes after the clear: the cost of the frame, which the
// tests bound.
std::uint32_t render(const UiView& view, Framebuffer& fb);

}  // namespace xbike
