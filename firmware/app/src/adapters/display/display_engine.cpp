#include "display_engine.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/time_units.h>

#include "perf_stats.h"  // bench counters; empty in release

LOG_MODULE_REGISTER(xbike_display, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app::display {

DisplayEngine::DisplayEngine(DisplayDevice &device, k_thread_stack_t *stack, std::size_t stack_size,
			     const EngineConfig &config)
    : device_(device), stack_(stack), stack_size_(stack_size), config_(config),
      panel_(device, ControlConfig{config.contrast_full, config.contrast_dim, config.full_refresh_ms,
			     config.promote_permille, config.max_write_bytes})
{
	k_mutex_init(&lock_);
	k_condvar_init(&idle_cv_);
	k_sem_init(&wake_, 0, 1);
}

int DisplayEngine::init()
{
	if (!started_) {
		started_ = true;
		k_thread_create(&thread_, stack_, stack_size_, run, this, nullptr, nullptr,
				config_.thread_priority, 0, K_NO_WAIT);
		k_thread_name_set(&thread_, "display");
		perf::watch_display_thread(&thread_, stack_size_);
	}
	return 0;
}

void DisplayEngine::write_frame(const Framebuffer &frame)
{
	k_mutex_lock(&lock_, K_FOREVER);  // held by the display thread only for a pointer swap
	const bool no_panel = atomic_get(&disabled_) != 0;
	if (frame_pending_ && !no_panel) {
		atomic_inc(&dropped_);  // newest wins (D8)
	}
	*pending_ = frame;  // without a panel: kept for the moment one comes up (D1)
	frame_pending_ = true;
	if (!no_panel) {
		idle_ = false;
	}
	k_mutex_unlock(&lock_);
	if (!no_panel) {
		k_sem_give(&wake_);
	}
}

void DisplayEngine::set_power(UiBrightness level)
{
	k_mutex_lock(&lock_, K_FOREVER);
	const bool no_panel = atomic_get(&disabled_) != 0;
	want_ = level;
	if (!no_panel) {
		idle_ = false;
	}
	k_mutex_unlock(&lock_);
	if (!no_panel) {
		k_sem_give(&wake_);
	}
}

DisplayStats DisplayEngine::stats() const
{
	DisplayStats s;
	s.frames_written = static_cast<std::uint32_t>(atomic_get(&written_));
	s.frames_skipped = static_cast<std::uint32_t>(atomic_get(&skipped_));
	s.full_writes = static_cast<std::uint32_t>(atomic_get(&full_));
	s.frames_dropped = static_cast<std::uint32_t>(atomic_get(&dropped_));
	s.errors = static_cast<std::uint32_t>(atomic_get(&errors_));
	s.backoffs = static_cast<std::uint32_t>(atomic_get(&backoffs_));
	s.start_retries = static_cast<std::uint32_t>(atomic_get(&start_retries_));
	s.disabled = atomic_get(&disabled_) != 0;
	s.searching = s.disabled;  // this adapter never stops looking for its panel (D1)
	return s;
}

bool DisplayEngine::wait_idle(std::int32_t timeout_ms)
{
	const k_timepoint_t end = sys_timepoint_calc(K_MSEC(timeout_ms));
	k_mutex_lock(&lock_, K_FOREVER);
	// Without a panel the thread reports idle between bring-up attempts and not during one: an
	// attempt that finds the panel leaves it lit until bring_up() has blanked it (D14).
	while (!idle_) {
		if (k_condvar_wait(&idle_cv_, &lock_, sys_timepoint_timeout(end)) != 0) {
			break;
		}
	}
	const bool idle = idle_;
	k_mutex_unlock(&lock_);
	return idle;
}

void DisplayEngine::run(void *self, void *, void *)
{
	static_cast<DisplayEngine *>(self)->thread_main();
}

// D1: no panel at start-up. Retried every backoff_ms for ever: a loose wire, a slow power-up or a
// panel connected later comes up without a reboot. Between attempts the bus sleeps and wait_idle()
// does not wait; requests only replace each other in the mailbox. Cost with no panel fitted: one
// wake-up per attempt and one NAKed address byte on the bus (docs/perf-ledger.md section 3).
void DisplayEngine::search()
{
	k_mutex_lock(&lock_, K_FOREVER);
	atomic_set(&disabled_, 1);
	k_mutex_unlock(&lock_);
	int rc = 0;
	do {
		device_.idle();  // the bus sleeps between attempts
		k_mutex_lock(&lock_, K_FOREVER);
		idle_ = true;
		k_condvar_broadcast(&idle_cv_);
		k_mutex_unlock(&lock_);
		k_sleep(K_MSEC(config_.backoff_ms));  // requests do not wake this sleep
		k_mutex_lock(&lock_, K_FOREVER);
		idle_ = false;  // an attempt that succeeds leaves the panel lit until bring_up()
		k_mutex_unlock(&lock_);
		atomic_inc(&start_retries_);
		rc = device_.start();
		if (rc != 0) {
			atomic_inc(&errors_);
		}
	} while (rc != 0);
	k_mutex_lock(&lock_, K_FOREVER);
	atomic_set(&disabled_, 0);
	k_mutex_unlock(&lock_);
	LOG_INF("display: panel found after %u retries",
		static_cast<unsigned>(atomic_get(&start_retries_)));
}

void DisplayEngine::thread_main()
{
	const int rc = device_.start();
	if (rc != 0) {
		atomic_inc(&errors_);
		LOG_WRN("display: not found (%d), running without it, retrying every %u ms", rc,
			config_.backoff_ms);
		search();
	}
	// D22: asleep and cleared before the first request (panel_control.h).
	const perf::Stamp clear_start = perf::begin();
	panel_.bring_up();
	perf::display_write(clear_start, panel_.content_known(), true, panel_.traffic().bus_bytes,
			    panel_.traffic().writes);
	if (panel_.power() == PanelControl::Power::Off) {
		perf::panel_power(false);
	} else {
		retry_at_ = k_uptime_get() + config_.backoff_ms;  // the blank failed: retry it later
	}
	account_errors();
	LOG_INF("display: panel found");

	for (;;) {
		const std::int64_t now = k_uptime_get();
		k_timeout_t wait = next_wait(now);
		k_mutex_lock(&lock_, K_FOREVER);
		const bool quiet = nothing_to_do();
		k_mutex_unlock(&lock_);
		if (quiet) {
			device_.idle();  // not under lock_: the app thread never waits for the bus
			// idle_ (what wait_idle() reports) only once the bus is asleep, and only if no
			// request came in meanwhile (that one also gave wake_: the take below returns at
			// once). Also inside a pause: with nothing to do there is no need to wait for its
			// end (and wait_idle() before System OFF must not wait it out).
			k_mutex_lock(&lock_, K_FOREVER);
			if (nothing_to_do()) {
				idle_ = true;
				k_condvar_broadcast(&idle_cv_);
			}
			k_mutex_unlock(&lock_);
			wait = K_FOREVER;
		} else if (K_TIMEOUT_EQ(wait, K_FOREVER)) {
			wait = K_NO_WAIT;
		}
		(void)k_sem_take(&wake_, wait);
		if (k_uptime_get() < backoff_until_) {
			// Requests stay in the mailbox, newest wins. Exception (D14): a wanted Off gets
			// one attempt per pause, so System OFF does not wait out the pause with the
			// panel lit (and gives up after its 300 ms if that attempt fails too).
			if (off_wanted_in_pause()) {
				off_tried_for_ = backoff_until_;
				pass();
				off_tried_for_ = backoff_until_;  // a failure started a new pause: tried there too
			}
			continue;
		}
		pass();
	}
}

// Inside a pause: Off is wanted and not yet tried in this pause. A panel already off costs no bus
// call (the pass only drops the frame), so it needs no limit.
bool DisplayEngine::off_wanted_in_pause() const
{
	k_mutex_lock(&lock_, K_FOREVER);
	const bool off = want_ == UiBrightness::Off;
	k_mutex_unlock(&lock_);
	return off && (panel_.power() == PanelControl::Power::Off || off_tried_for_ != backoff_until_);
}

bool DisplayEngine::nothing_to_do() const
{
	return !frame_pending_ && want_ == target_ && panel_.power() != PanelControl::Power::Unknown &&
	       !repair_wanted();
}

bool DisplayEngine::repair_wanted() const
{
	return target_ != UiBrightness::Off && !panel_.content_known();
}

k_timeout_t DisplayEngine::next_wait(std::int64_t now) const
{
	if (now < backoff_until_) {
		return K_MSEC(backoff_until_ - now);
	}
	if (panel_.power() == PanelControl::Power::Unknown || repair_wanted()) {  // retry it later
		return now < retry_at_ ? K_MSEC(retry_at_ - now) : K_NO_WAIT;
	}
	return K_FOREVER;
}

void DisplayEngine::pass()
{
	const atomic_val_t errors_before = atomic_get(&errors_);
	bool have_frame = false;
	k_mutex_lock(&lock_, K_FOREVER);
	if (frame_pending_) {
		Framebuffer *const taken = pending_;
		pending_ = work_;
		work_ = taken;
		frame_pending_ = false;
		have_frame = true;
	}
	target_ = want_;
	k_mutex_unlock(&lock_);

	const PanelControl::Power before = panel_.power();
	const bool woke = apply_power(target_) && target_ != UiBrightness::Off &&
			  (before == PanelControl::Power::Off || before == PanelControl::Power::Unknown);
	if (have_frame) {
		if (target_ == UiBrightness::Off) {
			atomic_inc(&dropped_);  // never written to a panel that is to be blank
		} else {
			// work_ is the display thread's until the next swap: show() may use it as scratch.
			const perf::Stamp write_start = perf::begin();
			const Shown shown = panel_.show(*work_, k_uptime_get());
			if (shown == Shown::Full) {
				atomic_inc(&full_);
			}
			if (shown == Shown::Skipped) {
				atomic_inc(&skipped_);
				perf::display_skip();
			} else {
				const bool written = shown != Shown::Failed;
				perf::display_write(write_start, written, shown == Shown::Full,
						    panel_.traffic().bus_bytes, panel_.traffic().writes);
				atomic_inc(written ? &written_ : &dropped_);
			}
		}
	} else if (repair_wanted() && panel_.power() != PanelControl::Power::Unknown &&
		   (woke || k_uptime_get() >= retry_at_)) {
		// Lit, and a failed call left the panel unknown, and no frame came: rewrite the whole
		// panel with what it should show. After backoff_ms; at once, one attempt, when this
		// pass just woke the panel (the rider is looking: no stale picture for the rest of
		// the back-off). Bounded: a later failure sets retry_at_ again.
		const perf::Stamp write_start = perf::begin();
		const bool ok = panel_.repair(k_uptime_get()) == Shown::Full;
		perf::display_write(write_start, ok, true, panel_.traffic().bus_bytes, panel_.traffic().writes);
		if (ok) {
			atomic_inc(&full_);
		}
	}
	account_errors();

	// Only a pass that failed again starts a pause: a pass with nothing to do (the mailbox
	// emptied during the pause) leaves the counter as it is and the thread goes idle.
	const bool failed_now = atomic_get(&errors_) != errors_before;
	if (failed_now) {
		retry_at_ = k_uptime_get() + config_.backoff_ms;  // a repair, if one is wanted, waits
	}
	const std::uint32_t in_a_row = panel_.consecutive_errors();
	if (failed_now && in_a_row >= config_.errors_before_backoff) {
		atomic_inc(&backoffs_);
		if (!backing_off_) {  // once per run of errors, not every pause
			backing_off_ = true;
			LOG_WRN("display: %u errors in a row, pausing %u ms each time until a call succeeds",
				in_a_row, config_.backoff_ms);
		}
		device_.recover();  // the failure that led here already made the content unknown
		backoff_until_ = k_uptime_get() + config_.backoff_ms;
	}
}

// Brings the panel to `target` (panel_control.h). A state that failed is retried after backoff_ms.
bool DisplayEngine::apply_power(UiBrightness target)
{
	const PanelControl::Power before = panel_.power();
	const bool ok = panel_.apply_power(target);
	if (!ok) {
		retry_at_ = k_uptime_get() + config_.backoff_ms;
	} else if (panel_.power() != before) {
		perf::panel_power(panel_.power() != PanelControl::Power::Off);
	}
	return ok;
}

// Mirrors the panel's error count into the counter stats() reads; logs once per run of errors.
void DisplayEngine::account_errors()
{
	const std::uint32_t errors = panel_.errors();
	if (errors != errors_seen_) {
		atomic_add(&errors_, static_cast<atomic_val_t>(errors - errors_seen_));
		errors_seen_ = errors;
		if (!logged_run_) {
			logged_run_ = true;
			LOG_WRN("display: %s failed (%d)", panel_.last_failure(), panel_.last_rc());
		}
	}
	if (panel_.consecutive_errors() == 0) {
		logged_run_ = false;
		backing_off_ = false;
	}
}

} // namespace xbike::app::display
