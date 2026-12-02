#include "app_thread.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>  // IS_ENABLED

#include <xbike/ticks.h>  // kNoDeadline

#include "perf_stats.h"  // bench counters; empty in release

LOG_MODULE_REGISTER(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {
K_THREAD_STACK_DEFINE(app_stack, CONFIG_XBIKE_APP_STACK_SIZE);
} // namespace

Boot make_boot(const ResetInfo &reset, const BootPower &power, const StoredState &stored,
	       const BootInfo &info)
{
	Boot b{};
	b.reset_reason = reset.reason;
	b.previous_uptime_s = reset.previous_uptime_s;
	b.battery_mv = power.battery_mv;
	b.usb_present = power.usb_present;
	b.charging = power.charging;
	b.restored_level = stored.level;
	for (std::size_t i = 0; i < CrashLoop::kResets; ++i) {
		b.crash_uptimes[i] = stored.crash_uptimes[i];
	}
	b.crash_count = stored.crash_count;
	b.journal_suppressed = stored.journal_suppressed;
	b.store_flags = stored.flags;
	b.fault_valid = reset.fault_valid;
	b.fault_pc = reset.fault_pc;
	b.fault_lr = reset.fault_lr;
	b.fault_reason = reset.fault_reason;
	b.journal_bytes = stored.journal_bytes;
	b.journal_len = stored.journal_len;
	b.pulses_per_rev = CONFIG_XBIKE_PULSES_PER_REV;
	b.matter_enabled = IS_ENABLED(CONFIG_XBIKE_MATTER);
	b.up_held = info.buttons.up_pressed;
	b.down_held = info.buttons.down_pressed;
	b.fw_version = info.fw_version;
	b.address_tail = info.address_tail;
	return b;
}

AppThread::AppThread(AppCore &core, EventQueue &events, const Adapters &adapters)
	: core_(core), events_(events), adapters_(adapters)
{
}

void AppThread::init()
{
	k_timer_init(&tick_timer_, on_timer, nullptr);
	k_timer_user_data_set(&tick_timer_, this);
	k_timer_init(&deadline_timer_, on_timer, nullptr);
	k_timer_user_data_set(&deadline_timer_, this);
}

// ISR context: both timers just post a Tick, saying which timer it was (only the 1 Hz one owes
// notifications); the core works out which deadline fell due.
void AppThread::on_timer(k_timer *timer)
{
	auto *self = static_cast<AppThread *>(k_timer_user_data_get(timer));
	const TickKind kind = timer == &self->tick_timer_ ? TickKind::Periodic : TickKind::Deadline;
	self->events_.post_from_isr(Event::of(now_ticks(), Tick{kind}));
}

void AppThread::start()
{
	k_thread_create(&thread_, app_stack, K_THREAD_STACK_SIZEOF(app_stack), run, this, nullptr,
			nullptr, CONFIG_XBIKE_APP_THREAD_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&thread_, "app");
	perf::watch_app_thread(&thread_, K_THREAD_STACK_SIZEOF(app_stack));
}

void AppThread::run(void *self_ptr, void *, void *)
{
	auto *self = static_cast<AppThread *>(self_ptr);
	for (;;) {
		Event e;
		if (self->events_.take(e, K_MSEC(CONFIG_XBIKE_WDT_FEED_INTERVAL_MS))) {
			perf::queue_depth(self->events_);
			self->handle(e);
		} else {
			perf::feed_wake();  // woke only for the feed below
		}
		self->adapters_.watchdog->feed();
	}
}

void AppThread::handle(const Event &e)
{
	if (observer_ != nullptr) {
		observer_(e);
	}
	const std::uint32_t lost = events_.lost();
	if (lost != lost_seen_) {
		LOG_WRN("event queue full: %u events lost so far", lost);
		lost_seen_ = lost;
	}
	out_.clear();
	const perf::Stamp handle_start = perf::begin();
	core_.handle(e, out_);
	perf::handled(e, handle_start, out_.size());
	// Bench trace (CONFIG_XBIKE_TRACE_RIDE): always compiled, so every build checks it.
	if constexpr (IS_ENABLED(CONFIG_XBIKE_TRACE_RIDE)) {
		if (e.type == EventType::ReedEdge) {
			const UiView &v = core_.ui_view();
			LOG_INF("trace: t=%u reed=%d acc=%u active=%d screen=%d rpm=%u",
				static_cast<unsigned>(e.ticks * 1000 / kTicksPerSecond), e.reed.closed ? 1 : 0,
				core_.accepted_pulses(), core_.state() == DeviceState::Active ? 1 : 0,
				static_cast<int>(v.screen), v.cadence_rpm);
		}
	}
	const perf::Stamp execute_start = perf::begin();
	for (std::size_t i = 0; i < out_.size(); ++i) {
		execute(out_[i]);
	}
	perf::executed(execute_start);
	out_.clear();
	if (post_handler_ != nullptr) {  // FW2.7: diagnostics snapshot
		post_handler_(core_, out_.overflows());
	}
}

// D14: the core queued DisplayPower{Off} just before a shutdown command. This thread is
// cooperative, so the display thread runs only while this one blocks here. Bounded: on a timeout
// (a slow or failing bus) the shutdown goes on with the panel possibly lit.
void AppThread::wait_for_display()
{
	if (adapters_.display != nullptr && !adapters_.display->wait_idle(kDisplayShutdownWaitMs)) {
		LOG_WRN("display: not idle after %d ms, shutting down anyway", kDisplayShutdownWaitMs);
	}
}

void AppThread::execute(const Command &c)
{
	switch (c.type) {
	case CommandType::NotifyCsc:
		adapters_.ble->notify_csc(c.csc);
		break;
	case CommandType::NotifyCps:
		adapters_.ble->notify_cps(c.cps);
		break;
	case CommandType::SetBatteryLevel:
		adapters_.ble->set_battery_level(c.battery_level.percent);
		break;
	case CommandType::SetBatteryStatus:  // ble adapter (R7): Battery Level Status
		adapters_.ble->set_battery_status(c.battery_status);
		break;
	case CommandType::AdvStart:
		adapters_.ble->adv_start(c.adv_start.interval_units);
		break;
	case CommandType::AdvStop:
		adapters_.ble->adv_stop();
		break;
	case CommandType::DisconnectAll:
		adapters_.ble->disconnect_all();
		break;
#if defined(CONFIG_XBIKE_MATTER)
	case CommandType::StartMatter:
		adapters_.home->start_matter();
		break;
	case CommandType::ReportHomeSetpoint:
		adapters_.home->report_setpoint(c.home_setpoint.centi_degrees);
		break;
	case CommandType::ReportHomeMode:
		adapters_.home->report_mode(c.home_mode.mode);
		break;
	case CommandType::ReportHomeLocalTemperature:
		adapters_.home->report_local_temperature(c.home_local_temperature.centi_degrees);
		break;
#else
	case CommandType::StartMatter:
	case CommandType::ReportHomeSetpoint:
	case CommandType::ReportHomeMode:
	case CommandType::ReportHomeLocalTemperature:
		// The core never sends these with matter_enabled = false; ignore rather than crash.
		LOG_WRN("home command %u in a ble_only build", static_cast<unsigned>(c.type));
		break;
#endif
	case CommandType::SampleBattery:
		adapters_.power->sample_battery();
		break;
	case CommandType::EnterLowBattery:
		wait_for_display();  // D14: the panel is blank before System OFF
		adapters_.power->enter_low_battery();
		break;
	case CommandType::PersistLevel:
		adapters_.store->persist_level(c.persist_level);
		break;
	case CommandType::PersistCrashLoop:
		adapters_.store->persist_crash_loop(c.persist_crash_loop);
		break;
	case CommandType::JournalPersist:
		adapters_.store->journal_persist(c.journal_persist);
		break;
	case CommandType::Led:
		adapters_.led->set(c.led.pattern);
		break;
	case CommandType::ArmTick:
		if (c.arm_tick.on != tick_on_) {
			tick_on_ = c.arm_tick.on;
			if (tick_on_) {
				k_timer_start(&tick_timer_, K_SECONDS(1), K_SECONDS(1));
			} else {
				k_timer_stop(&tick_timer_);
			}
		}
		break;
	case CommandType::ArmTimer:
		if (c.arm_timer.delay_ticks == kNoDeadline) {
			k_timer_stop(&deadline_timer_);
		} else {
			k_timer_start(&deadline_timer_,
				      K_TICKS(static_cast<k_ticks_t>(c.arm_timer.delay_ticks)), K_NO_WAIT);
		}
		break;
	case CommandType::DisplayFrame:
		if constexpr (IS_ENABLED(CONFIG_XBIKE_TRACE_RIDE)) {
			LOG_INF("trace: frame t=%u screen=%d rpm=%u", static_cast<unsigned>(k_uptime_get_32()),
				static_cast<int>(core_.ui_view().screen), core_.ui_view().cadence_rpm);
		}
		perf::frame(core_);  // bench only: times a render of this view, even with no display
		if (adapters_.display != nullptr) {
			adapters_.display->write_frame(core_.framebuffer());
		}
		break;
	case CommandType::DisplayPower:
		if (adapters_.display != nullptr) {
			adapters_.display->set_power(c.display_power.level);
		}
		break;
	case CommandType::GripPower:
		if (adapters_.grip != nullptr) {
			adapters_.grip->set_power(c.grip_power.on);
		}
		break;
	case CommandType::EnterBootloader:
		if (adapters_.enter_bootloader != nullptr) {
			wait_for_display();  // D14: the panel is blank before the restart
			adapters_.enter_bootloader();  // does not return
		}
		LOG_WRN("EnterBootloader: no bootloader adapter");
		break;
	}
}

} // namespace xbike::app
