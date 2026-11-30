#pragma once
// Counters of the display adapter (docs/firmware-architecture.md 3.2: display errors never reach
// the core; the adapter counts them for diagnostics). Zephyr-free. Read from any thread.
#include <cstdint>

namespace xbike::app {

struct DisplayStats {
	std::uint32_t frames_written = 0;  // frames the panel accepted (sent to it)
	std::uint32_t frames_skipped = 0;  // identical to what the panel showed: nothing sent
	std::uint32_t full_writes = 0;     // whole-panel writes (frames and repairs; not the clear)
	std::uint32_t frames_dropped = 0;  // replaced in the mailbox, discarded by Off, or failed
	std::uint32_t errors = 0;          // failed device calls (start, write, blank, contrast)
	std::uint32_t backoffs = 0;        // times the adapter paused after repeated errors
	std::uint32_t start_retries = 0;   // bring-up attempts after the first one failed (D1)
	// No panel up: requests never reach the bus. With `searching` the adapter keeps trying to bring
	// a panel up (one attempt per back-off time, D1); without it there is no panel in this build.
	bool disabled = false;
	bool searching = false;
};

// The adapter linked into this build (display_ssd1306.cpp; display_null.cpp: disabled, all 0).
DisplayStats display_stats();

} // namespace xbike::app
