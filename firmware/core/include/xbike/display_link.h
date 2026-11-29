#pragma once
// DisplayLink: what the display adapter has been told, and the one framebuffer it reads
// (docs/firmware-architecture.md 3.2, 5.4). Part of AppCore; no clock, no allocation.
//
// The UI model says per call whether the picture changed (UiResult::view_changed); note() collects
// that over one handled event, flush() then emits at most one DisplayPower and one DisplayFrame:
//   DisplayPower  whenever the view's brightness differs from what the panel was last told;
//   DisplayFrame  when the picture changed and the panel was last told it is on. The frame is
//                 rendered into framebuffer() first; the command carries no pixels.
// A command the queue has no room for is not lost: the state it would have set is kept pending
// and flush() tries again with the next event. So the panel always converges on the view, and it
// is never sent a frame while it was told Off.
#include <cstdint>

#include "xbike/app_events.h"
#include "xbike/ui_model.h"
#include "xbike/ui_view.h"

namespace xbike {

class DisplayLink {
 public:
  void note(const UiResult& r) { redraw_ = redraw_ || r.view_changed; }
  void flush(const UiView& view, CommandQueue& out);
  // Puts the panel to sleep at once (before System OFF), whatever the view says.
  bool power_off(CommandQueue& out);  // true once the panel has been told Off

  const Framebuffer& framebuffer() const { return fb_; }
  UiBrightness told() const { return told_; }

 private:
  Framebuffer fb_{};
  UiBrightness told_ = UiBrightness::Off;  // the adapter starts with the panel asleep
  bool redraw_ = false;
};

}  // namespace xbike
