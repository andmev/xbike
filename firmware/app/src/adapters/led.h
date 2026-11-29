#pragma once
// Adapter `led`: the on-board LEDs (docs/firmware-architecture.md 3.2, 5.6: LEDs off in normal
// use, short patterns only). Package FW2.5.
//
// Posts: nothing.
// Executes (always called on the app thread, or main before it starts): Led -> set
// Threading: set() must return at once; a pattern runs on its own timer/work item.
#include <xbike/app_events.h>

namespace xbike::app {

class Leds {
 public:
	// Configures the LED pins (all off). Called before the Boot event. 0 or -errno.
	virtual int init() = 0;
	virtual void set(LedPattern pattern) = 0;

 protected:
	~Leds() = default;
};

// The implementation linked into this build (null stub until FW2.5).
Leds &led_adapter();

} // namespace xbike::app
