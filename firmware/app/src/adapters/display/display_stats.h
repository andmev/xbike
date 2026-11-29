#pragma once
// Counters of the display adapter (docs/firmware-architecture.md 3.2: display errors never reach
// the core; the adapter counts them for diagnostics). Zephyr-free. Read from any thread.
#include <cstdint>

namespace xbike::app {

struct DisplayStats {
	std::uint32_t frames_written = 0;  // full frames the panel accepted
	std::uint32_t frames_dropped = 0;  // replaced in the mailbox, discarded by Off, or failed
	std::uint32_t errors = 0;          // failed device calls (start, write, blank, contrast)
	std::uint32_t backoffs = 0;        // times the adapter paused after repeated errors
	bool disabled = false;             // no display at boot (D1): every call is a no-op
};

// The adapter linked into this build (display_ssd1306.cpp).
DisplayStats display_stats();

// Waits until the display thread has applied every pending request (e.g. DisplayPower{Off} before
// System OFF or the bootloader restart, D14), at most `timeout_ms`. Call from the app thread: it
// blocks the caller, so the display thread can run. true = idle (or no display); false = timeout
// (a slow or failing bus, or the adapter is backing off).
bool display_wait_idle(std::int32_t timeout_ms);

} // namespace xbike::app
