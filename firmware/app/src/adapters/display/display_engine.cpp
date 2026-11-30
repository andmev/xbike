#include "display_engine.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/time_units.h>

#include "perf_stats.h"  // bench counters; empty in release

LOG_MODULE_REGISTER(xbike_display, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app::display {

DisplayEngine::DisplayEngine(DisplayDevice &device, k_thread_stack_t *stack, std::size_t stack_size,
			     const EngineConfig &config)
	: device_(device), stack_(stack), stack_size_(stack_size), config_(config)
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
	if (atomic_get(&disabled_) != 0) {
		return;
	}
	k_mutex_lock(&lock_, K_FOREVER);  // held by the display thread only for a pointer swap
	if (frame_pending_) {
		atomic_inc(&dropped_);  // newest wins (D8)
	}
	*pending_ = frame;
	frame_pending_ = true;
	idle_ = false;
	k_mutex_unlock(&lock_);
	k_sem_give(&wake_);
}

void DisplayEngine::set_power(UiBrightness level)
{
	if (atomic_get(&disabled_) != 0) {
		return;
	}
	k_mutex_lock(&lock_, K_FOREVER);
	want_ = level;
	idle_ = false;
	k_mutex_unlock(&lock_);
	k_sem_give(&wake_);
}

DisplayStats DisplayEngine::stats() const
{
	DisplayStats s;
	s.frames_written = static_cast<std::uint32_t>(atomic_get(&written_));
	s.frames_dropped = static_cast<std::uint32_t>(atomic_get(&dropped_));
	s.errors = static_cast<std::uint32_t>(atomic_get(&errors_));
	s.backoffs = static_cast<std::uint32_t>(atomic_get(&backoffs_));
	s.disabled = atomic_get(&disabled_) != 0;
	return s;
}

bool DisplayEngine::wait_idle(std::int32_t timeout_ms)
{
	const k_timepoint_t end = sys_timepoint_calc(K_MSEC(timeout_ms));
	k_mutex_lock(&lock_, K_FOREVER);
	while (!idle_ && atomic_get(&disabled_) == 0) {
		if (k_condvar_wait(&idle_cv_, &lock_, sys_timepoint_timeout(end)) != 0) {
			break;
		}
	}
	const bool idle = idle_ || atomic_get(&disabled_) != 0;
	k_mutex_unlock(&lock_);
	return idle;
}

void DisplayEngine::run(void *self, void *, void *)
{
	static_cast<DisplayEngine *>(self)->thread_main();
}

void DisplayEngine::thread_main()
{
	const int rc = device_.start();
	if (rc != 0) {
		// D1: no display. Every later call returns at once; the thread ends here.
		atomic_inc(&errors_);
		atomic_set(&disabled_, 1);
		LOG_WRN("display: not found (%d), running without it", rc);
		device_.idle();  // leave the bus asleep for good
		k_mutex_lock(&lock_, K_FOREVER);
		frame_pending_ = false;
		k_condvar_broadcast(&idle_cv_);
		k_mutex_unlock(&lock_);
		return;
	}
	// The driver's init ends with the display on, showing whatever the RAM held at power-up: blank
	// it first, then clear the RAM, so the first wake never shows garbage (D22).
	(void)apply_power(UiBrightness::Off);
	pages_ = PageFrame{};
	const perf::Stamp clear_start = perf::begin();
	perf::display_write(clear_start, check(device_.write(pages_), "clear"), perf::kFullFrameBusBytes);
	LOG_INF("display: panel found");

	for (;;) {
		const std::int64_t now = k_uptime_get();
		k_timeout_t wait = next_wait(now);
		if (K_TIMEOUT_EQ(wait, K_FOREVER)) {
			k_mutex_lock(&lock_, K_FOREVER);
			const bool quiet = nothing_to_do();
			k_mutex_unlock(&lock_);
			if (quiet) {
				device_.idle();  // not under lock_: the app thread never waits for the bus
				// idle_ (what wait_idle() reports) only once the bus is asleep, and only if
				// no request came in meanwhile (that one also gave wake_: the take below
				// returns at once).
				k_mutex_lock(&lock_, K_FOREVER);
				if (nothing_to_do()) {
					idle_ = true;
					k_condvar_broadcast(&idle_cv_);
				}
				k_mutex_unlock(&lock_);
			} else {
				wait = K_NO_WAIT;
			}
		}
		(void)k_sem_take(&wake_, wait);
		if (k_uptime_get() < backoff_until_) {
			continue;  // requests stay in the mailbox, newest wins
		}
		pass();
	}
}

bool DisplayEngine::nothing_to_do() const
{
	return !frame_pending_ && want_ == target_ && panel_ != Panel::Unknown;
}

k_timeout_t DisplayEngine::next_wait(std::int64_t now) const
{
	if (now < backoff_until_) {
		return K_MSEC(backoff_until_ - now);
	}
	if (panel_ == Panel::Unknown) {  // a power state failed to apply: retry it later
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

	(void)apply_power(target_);
	if (have_frame) {
		if (target_ == UiBrightness::Off) {
			atomic_inc(&dropped_);  // never written to a panel that is to be blank
		} else {
			to_pages(*work_, pages_);
			const perf::Stamp write_start = perf::begin();
			const bool written = check(device_.write(pages_), "write");
			perf::display_write(write_start, written, perf::kFullFrameBusBytes);
			if (written) {
				atomic_inc(&written_);
			} else {
				atomic_inc(&dropped_);
			}
		}
	}

	// Only a pass that failed again starts a pause: a pass with nothing to do (the mailbox
	// emptied during the pause) leaves the counter as it is and the thread goes idle.
	const bool failed_now = atomic_get(&errors_) != errors_before;
	if (failed_now && consecutive_errors_ >= config_.errors_before_backoff) {
		atomic_inc(&backoffs_);
		if (!backing_off_) {  // once per run of errors, not every pause
			backing_off_ = true;
			LOG_WRN("display: %u errors in a row, pausing %u ms each time until a call succeeds",
				consecutive_errors_, config_.backoff_ms);
		}
		device_.recover();
		backoff_until_ = k_uptime_get() + config_.backoff_ms;
	}
}

// Brings the panel to `target`. Returns false (and leaves the panel Unknown) if a call failed; the
// caller's loop retries it.
bool DisplayEngine::apply_power(UiBrightness target)
{
	const Panel want = target == UiBrightness::Off   ? Panel::Off
			   : target == UiBrightness::Dim ? Panel::Dim
							 : Panel::Full;
	if (panel_ == want) {
		return true;
	}
	bool ok;
	if (want == Panel::Off) {
		ok = check(device_.blanking_on(), "blank");
	} else {
		const std::uint8_t contrast =
			want == Panel::Full ? config_.contrast_full : config_.contrast_dim;
		ok = check(device_.set_contrast(contrast), "contrast");
		if (ok && (panel_ == Panel::Off || panel_ == Panel::Unknown)) {
			ok = check(device_.blanking_off(), "unblank");
		}
	}
	panel_ = ok ? want : Panel::Unknown;
	if (ok) {
		perf::panel_power(want != Panel::Off);
	}
	if (!ok) {
		retry_at_ = k_uptime_get() + config_.backoff_ms;
	}
	return ok;
}

bool DisplayEngine::check(int rc, const char *what)
{
	if (rc == 0) {
		consecutive_errors_ = 0;
		backing_off_ = false;
		return true;
	}
	atomic_inc(&errors_);
	if (consecutive_errors_ == 0) {
		LOG_WRN("display: %s failed (%d)", what, rc);  // once per run of errors
	}
	++consecutive_errors_;
	return false;
}

} // namespace xbike::app::display
