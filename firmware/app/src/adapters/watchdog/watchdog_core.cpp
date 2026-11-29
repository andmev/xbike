#include "watchdog_core.h"

namespace xbike::app::wdt {

namespace {
// The slow-RESET gesture needs the uptime of a boot that lived only 2..10 s, so for the first
// seconds it is refreshed every second; later the feed (at most every 20 s) is enough, because
// every other consumer needs "more than 10 s" or minutes (CrashLoop).
constexpr std::uint32_t kFastRefreshUntilS = kSlowResetMaxS + 2;
} // namespace

WatchdogCore::WatchdogCore(const WatchdogHal &hal) : hal_(hal)
{
	tick_.self = this;
	k_work_init_delayable(&tick_.work, tick);
}

void WatchdogCore::refresh_uptime()
{
	hal_.retained->uptime_s = hal_.uptime_s();
	retained_seal(*hal_.retained);
}

void WatchdogCore::cancel_ticker()
{
	k_work_cancel_delayable(&tick_.work);
}

void WatchdogCore::tick(k_work *work)
{
	auto *self = reinterpret_cast<TickCtx *>(k_work_delayable_from_work(work))->self;
	self->refresh_uptime();
	if (self->hal_.uptime_s() < kFastRefreshUntilS) {
		k_work_reschedule(&self->tick_.work, K_SECONDS(1));
	}
}

ResetInfo WatchdogCore::reset_info()
{
	// A soft reset or CPU lockup leaves the watchdog running with the old counter; keep it from
	// expiring during the rest of the boot (store.load(), battery measurement).
	if (hal_.running()) {
		hal_.feed_running();
	}
	const std::uint32_t cause = hal_.reset_cause();
	hal_.clear_reset_cause();
	const BootDecision d = retained_on_boot(*hal_.retained, cause);
	short_resets_ = d.short_resets;
	refresh_uptime();
	k_work_reschedule(&tick_.work, K_SECONDS(1));

	ResetInfo info;
	info.reason = d.reason;
	info.previous_uptime_s = d.previous_uptime_s;
	info.fault_valid = d.fault_valid;
	info.fault_pc = d.fault_pc;
	info.fault_lr = d.fault_lr;
	info.fault_reason = d.fault_reason;
	return info;
}

int WatchdogCore::start()
{
	int rc = hal_.install(kTimeoutMs);
	if (rc < 0) {
		return rc;
	}
	rc = hal_.setup();
	if (rc < 0) {
		return rc;
	}
	started_ = true;
	hal_.feed();  // a full 60 s from here, also when it was already running
	return 0;
}

void WatchdogCore::feed()
{
	if (started_) {
		hal_.feed();
	}
	refresh_uptime();
}

void WatchdogCore::on_fatal(std::uint32_t reason, std::uint32_t pc, std::uint32_t lr)
{
	retained_store_fault(*hal_.retained, pc, lr, reason);
	hal_.retained->uptime_s = hal_.uptime_s();
	retained_seal(*hal_.retained);
	hal_.reboot();
}

} // namespace xbike::app::wdt
