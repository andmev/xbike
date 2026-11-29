#include "xbike/display_link.h"

#include "xbike/screen_render.h"

namespace xbike {

void DisplayLink::flush(const UiView& view, CommandQueue& out) {
  if (view.brightness != told_ && out.push(Command::of(DisplayPower{view.brightness}))) {
    told_ = view.brightness;
  }
  if (view.screen == UiScreen::Off) {
    redraw_ = false;  // nothing is drawn while off; waking changes the view anyway
    return;
  }
  // The frame goes after the power command in the same queue: if that did not fit, neither does
  // this, so a panel told Off never gets a frame.
  if (!redraw_) return;
  render(view, fb_);
  if (out.push(Command::of(DisplayFrame{}))) redraw_ = false;
}

bool DisplayLink::power_off(CommandQueue& out) {
  if (told_ == UiBrightness::Off) return true;
  if (!out.push(Command::of(DisplayPower{UiBrightness::Off}))) return false;
  told_ = UiBrightness::Off;
  return true;
}

}  // namespace xbike
