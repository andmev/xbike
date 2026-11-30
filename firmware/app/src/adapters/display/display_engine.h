#pragma once
// The display adapter's logic (docs/firmware-architecture.md 3.3, 5.4, family D): a one-slot mailbox
// filled by the app thread and a display thread that does every bus operation through a
// DisplayDevice. The board wires it to the SSD1306 (display_ssd1306.cpp); the simulator tests wire it
// to a fake (firmware/app/tests/display).
//
// App thread side (Display interface): write_frame copies the 1024 bytes into the mailbox and
// returns; set_power replaces the wanted power state and returns. Neither waits for the bus: they
// hold a mutex only while the display thread swaps two pointers. The newest frame wins; a frame
// replaced before it was written is counted as dropped.
//
// Display thread, one pass per wake-up (the panel side is panel_control.h, Zephyr-free):
//   1. take the wanted power state and the pending frame (pointer swap, under the mutex);
//   2. apply the power state if it differs from the panel's: Off = blanking on; Dim/Full = contrast,
//      then blanking off (so a wake never flashes at the wrong brightness);
//   3. write the frame (converted to page layout here, not on the app thread), unless the panel
//      is to be Off, or the panel is known to show exactly this picture already (skipped: no bus
//      traffic at all; see PanelControl::content_known() for when the panel is "known").
// Order: the power state goes first, so a frame queued before Off is never written to the blanked
// panel (it is dropped), and a frame sent after a wake is written after the unblank. A frame already
// on the bus when Off arrives finishes first (a transfer cannot be aborted). Off and on again before
// the thread ran collapse into "on": the panel never blinks.
//
// Failures: a failed call is counted and its frame dropped; the next request is tried normally.
// After any failure the panel content is unknown (PanelControl::content_known()): the next write is
// the whole panel, and if no frame comes the thread rewrites the whole panel by itself after
// `backoff_ms` (repair), so a glitch cannot leave a half-written picture on a lit panel.
// After `errors_before_backoff` failures in a row the bus is recovered and the thread leaves the
// bus alone for `backoff_ms`; requests keep replacing each other in the mailbox meanwhile. Until a
// call succeeds again, each later failure starts another pause: a dead display costs one attempt
// per pause. A power state that failed to apply is retried with the next request, or after
// `backoff_ms` without one (D12, D13). A pending Off is still attempted once per pause, so System OFF
// never waits out a pause with the panel lit (D14).
//
// No panel at start-up (D1): if start() fails, the adapter reports disabled + searching, lets the
// bus sleep, reports idle, and tries start() again every `backoff_ms` for as long as it fails (a
// panel connected later comes up). Requests meanwhile only replace each other in the mailbox
// (nothing is counted as dropped, the thread is not woken, wait_idle() does not wait); once a
// panel comes up it is brought up as at boot and shows the newest request.
//
// Idle: with nothing pending and nothing to retry the thread calls device.idle() (outside the
// mutex), then reports idle to wait_idle() and blocks on a semaphore with no timeout: no periodic
// wake-ups. A pause that ends with nothing to do starts no new pause.
#include <zephyr/kernel.h>

#include <cstdint>

#include "adapters/display.h"
#include "display_device.h"
#include "display_stats.h"
#include "frame_convert.h"
#include "panel_control.h"

namespace xbike::app::display {

struct EngineConfig {
	std::uint8_t contrast_full;
	std::uint8_t contrast_dim;
	std::uint32_t backoff_ms;
	std::uint32_t errors_before_backoff;
	int thread_priority;
	std::uint32_t full_refresh_ms = 0;    // ControlConfig (panel_control.h)
	std::uint16_t promote_permille = 0;  // ControlConfig
	std::uint16_t max_write_bytes = kFramebufferBytes;  // ControlConfig
};

class DisplayEngine final : public Display {
 public:
	// `stack` must stay valid for ever; one engine per stack.
	DisplayEngine(DisplayDevice &device, k_thread_stack_t *stack, std::size_t stack_size,
		      const EngineConfig &config);

	// Starts the display thread, which brings the panel up asleep (blanked, RAM cleared) before it
	// takes the first request (D22). Returns at once; a missing panel shows up as stats().disabled
	// and stats().searching while the thread keeps looking for it.
	int init() override;
	void write_frame(const Framebuffer &frame) override;
	void set_power(UiBrightness level) override;

	bool wait_idle(std::int32_t timeout_ms) override;

	DisplayStats stats() const;

 private:
	static void run(void *self, void *, void *);
	void thread_main();
	void search();
	void pass();
	bool off_wanted_in_pause() const;
	bool apply_power(UiBrightness target);
	void account_errors();
	k_timeout_t next_wait(std::int64_t now) const;
	bool nothing_to_do() const;  // caller holds lock_
	bool repair_wanted() const;  // lit, but what the panel shows is unknown

	DisplayDevice &device_;
	k_thread_stack_t *stack_;
	std::size_t stack_size_;
	EngineConfig config_;
	k_thread thread_{};
	bool started_ = false;

	// Shared with the app thread, under lock_ (held only for these fields and the pointer swap,
	// never across a device call).
	mutable k_mutex lock_{};
	k_condvar idle_cv_{};
	k_sem wake_{};
	Framebuffer slots_[2]{};
	Framebuffer *pending_ = &slots_[0];
	Framebuffer *work_ = &slots_[1];
	bool frame_pending_ = false;
	UiBrightness want_ = UiBrightness::Off;
	bool idle_ = false;

	// Display thread only.
	PanelControl panel_;
	UiBrightness target_ = UiBrightness::Off;
	std::uint32_t errors_seen_ = 0;  // panel_.errors() already counted in errors_
	bool logged_run_ = false;   // this run of errors was logged (once per run)
	bool backing_off_ = false;  // since the last success (logs once per run of errors)
	std::int64_t backoff_until_ = 0;  // k_uptime_get() ms
	std::int64_t retry_at_ = 0;       // a failed power state or a repair is retried from then on
	std::int64_t off_tried_for_ = 0;  // the pause (its backoff_until_) a pending Off was tried in

	// Any thread.
	atomic_t written_ = ATOMIC_INIT(0);
	atomic_t skipped_ = ATOMIC_INIT(0);
	atomic_t full_ = ATOMIC_INIT(0);
	atomic_t dropped_ = ATOMIC_INIT(0);
	atomic_t errors_ = ATOMIC_INIT(0);
	atomic_t backoffs_ = ATOMIC_INIT(0);
	atomic_t start_retries_ = ATOMIC_INIT(0);
	atomic_t disabled_ = ATOMIC_INIT(0);  // set and cleared under lock_ (no panel up)
};

} // namespace xbike::app::display
