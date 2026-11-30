#include "replay.h"

#include <algorithm>

namespace xbike::perf {

const char* event_name(EventType t) {
  switch (t) {
    case EventType::ReedEdge: return "reed";
    case EventType::Tick: return "tick";
    case EventType::HomeSetpointWritten: return "home_setpoint";
    case EventType::HomeModeWritten: return "home_mode";
    case EventType::BleConnected: return "ble_conn";
    case EventType::BleDisconnected: return "ble_disc";
    case EventType::BleSubscribed: return "ble_sub";
    case EventType::BatterySample: return "battery";
    case EventType::ThreadState: return "thread";
    case EventType::MatterState: return "matter";
    case EventType::Boot: return "boot";
    case EventType::ButtonEdge: return "button";
    case EventType::GripEdge: return "grip";
  }
  return "?";
}

const char* command_name(CommandType t) {
  switch (t) {
    case CommandType::NotifyCsc: return "notify_csc";
    case CommandType::NotifyCps: return "notify_cps";
    case CommandType::SetBatteryLevel: return "battery_level";
    case CommandType::AdvStart: return "adv_start";
    case CommandType::AdvStop: return "adv_stop";
    case CommandType::DisconnectAll: return "disconnect_all";
    case CommandType::ReportHomeSetpoint: return "home_setpoint";
    case CommandType::ReportHomeMode: return "home_mode";
    case CommandType::ReportHomeLocalTemperature: return "home_temp";
    case CommandType::StartMatter: return "start_matter";
    case CommandType::SampleBattery: return "sample_battery";
    case CommandType::PersistLevel: return "persist_level";
    case CommandType::PersistCrashLoop: return "persist_crash";
    case CommandType::JournalPersist: return "journal";
    case CommandType::Led: return "led";
    case CommandType::EnterLowBattery: return "low_battery";
    case CommandType::ArmTick: return "arm_tick";
    case CommandType::ArmTimer: return "arm_timer";
    case CommandType::DisplayFrame: return "display_frame";
    case CommandType::DisplayPower: return "display_power";
    case CommandType::EnterBootloader: return "bootloader";
    case CommandType::SetBatteryStatus: return "battery_status";
    case CommandType::GripPower: return "grip_power";
  }
  return "?";
}

std::uint64_t Counters::commands_total() const {
  std::uint64_t n = 0;
  for (std::uint64_t c : commands) n += c;
  return n;
}

Counters Counters::operator-(const Counters& e) const {
  Counters d;
  for (std::size_t i = 0; i < events.size(); ++i) d.events[i] = events[i] - e.events[i];
  for (std::size_t i = 0; i < commands.size(); ++i) d.commands[i] = commands[i] - e.commands[i];
  d.ticks_periodic = ticks_periodic - e.ticks_periodic;
  d.ticks_deadline = ticks_deadline - e.ticks_deadline;
  d.feed_wakes = feed_wakes - e.feed_wakes;
  d.handled = handled - e.handled;
  return d;
}

Replay::Replay(const AppConfig& config) : core_(config) {}

void Replay::post(const Event& e) {
  advance_to(e.ticks);
  Event at = e;
  if (at.ticks < now_) at.ticks = now_;
  now_ = at.ticks;
  handle(at);
}

void Replay::run_until(std::uint64_t ticks) {
  advance_to(ticks);
  if (ticks > now_) now_ = ticks;
  account_feed(ticks);
}

// k_msgq_get(K_MSEC(20000)) in a loop: every 20 s without an event the thread wakes, feeds, and
// waits again for 20 s.
void Replay::account_feed(std::uint64_t t) {
  if (stopped_) return;
  while (t >= last_wake_ + kWdtFeedTicks) {
    last_wake_ += kWdtFeedTicks;
    ++counters_.feed_wakes;
  }
}

// Timers and replies due at or before `t`, earliest first (a timer due at the same tick as a
// script event comes first, as an expired k_timer posts before a later ISR would).
void Replay::advance_to(std::uint64_t t) {
  for (;;) {
    if (stopped_) return;
    std::uint64_t reply_at = replies_.empty() ? kNoDeadline : replies_.front().ticks;
    const std::uint64_t next = std::min({periodic_at_, deadline_at_, reply_at});
    if (next == kNoDeadline || next > t) return;
    now_ = std::max(now_, next);
    if (next == reply_at) {
      const Event e = replies_.front();
      replies_.erase(replies_.begin());
      handle(e);
    } else if (next == periodic_at_) {
      periodic_at_ = add_sat(periodic_at_, kSec);
      ++counters_.ticks_periodic;
      handle(Event::of(now_, Tick{TickKind::Periodic}));
    } else {
      deadline_at_ = kNoDeadline;
      ++counters_.ticks_deadline;
      handle(Event::of(now_, Tick{TickKind::Deadline}));
    }
  }
}

void Replay::handle(const Event& e) {
  if (stopped_) return;
  account_feed(e.ticks);
  if (e.ticks > last_wake_) last_wake_ = e.ticks;
  ++counters_.events[static_cast<std::size_t>(e.type)];
  ++counters_.handled;
  out_.clear();
  core_.handle(e, out_);
  for (std::size_t i = 0; i < out_.size(); ++i) apply(out_[i]);
  out_.clear();
}

void Replay::apply(const Command& c) {
  ++counters_.commands[static_cast<std::size_t>(c.type)];
  switch (c.type) {
    case CommandType::ArmTick:
      // k_timer_start(K_SECONDS(1), K_SECONDS(1)) only on a change, as the app thread does.
      if (c.arm_tick.on && periodic_at_ == kNoDeadline) periodic_at_ = add_sat(now_, kSec);
      if (!c.arm_tick.on) periodic_at_ = kNoDeadline;
      break;
    case CommandType::ArmTimer:
      deadline_at_ = c.arm_timer.delay_ticks == kNoDeadline ? kNoDeadline : add_sat(now_, c.arm_timer.delay_ticks);
      break;
    case CommandType::SampleBattery: {
      // The power adapter's burst: 5 conversions 3 ms apart, then one BatterySample.
      replies_.push_back(Event::of(now_ + 15ULL * kSec / 1000, BatterySample{3900, false, false}));
      std::stable_sort(replies_.begin(), replies_.end(), [](const Event& a, const Event& b) { return a.ticks < b.ticks; });
      break;
    }
    case CommandType::DisconnectAll:
      for (std::uint16_t conn = 1; conn <= 3; ++conn) replies_.push_back(Event::of(now_, BleDisconnected{conn}));
      break;
    case CommandType::DisplayFrame:
      if (sink_) {
        FrameRecord f;
        f.ticks = now_;
        f.view = core_.ui_view();
        app::display::to_pages(core_.framebuffer(), f.pages);
        f.frame = core_.framebuffer();
        sink_(f);
      }
      break;
    case CommandType::DisplayPower:
      if (power_sink_) power_sink_(now_, c.display_power.level);
      break;
    case CommandType::EnterLowBattery:
    case CommandType::EnterBootloader:
      stopped_ = true;
      break;
    default:
      break;
  }
}

void Script::pedal(std::uint64_t from, std::uint64_t to, const std::function<double(std::uint64_t)>& rpm,
                   double jitter, std::uint32_t seed) {
  std::uint32_t state = seed == 0 ? 1u : seed;
  std::uint64_t t = from;
  while (t < to) {
    add(Event::of(t, ReedEdge{true}));
    add(Event::of(t + 20ULL * kSec / 1000, ReedEdge{false}));
    state = state * 1664525u + 1013904223u;  // LCG: reproducible on every host
    const double u = static_cast<double>(state >> 8) / static_cast<double>(1u << 24) * 2.0 - 1.0;
    const double r = std::max(20.0, rpm(t));
    t += static_cast<std::uint64_t>(60.0 * kSec / r * (1.0 + jitter * u));
  }
}

void Script::press(ButtonId id, std::uint64_t at, std::uint64_t hold) {
  add(Event::of(at, ButtonEdge{id, true}));
  add(Event::of(at + hold, ButtonEdge{id, false}));
}

void Script::both(std::uint64_t at, std::uint64_t hold) {
  add(Event::of(at, ButtonEdge{ButtonId::Up, true}));
  add(Event::of(at + 30ULL * kSec / 1000, ButtonEdge{ButtonId::Down, true}));
  add(Event::of(at + hold, ButtonEdge{ButtonId::Down, false}));
  add(Event::of(at + hold + 40ULL * kSec / 1000, ButtonEdge{ButtonId::Up, false}));
}

void Script::connect(std::uint64_t at, std::uint16_t conn) {
  add(Event::of(at, BleConnected{conn}));
  add(Event::of(at + kSec / 2, BleSubscribed{conn, BleCharacteristic::Csc, true}));
}

void Script::sort() {
  std::stable_sort(events_.begin(), events_.end(), [](const Event& a, const Event& b) { return a.ticks < b.ticks; });
}

void Script::play(Replay& r) {
  sort();
  for (const Event& e : events_) r.post(e);
}

Boot product_boot(std::uint8_t level) {
  Boot b{};
  b.reset_reason = ResetReason::PowerOn;
  b.battery_mv = 3900;
  b.pulses_per_rev = 1;
  b.matter_enabled = false;
  b.restored_level = level;
  b.fw_version = "0.0.0-perf";
  b.address_tail = 0xBEEF;
  return b;
}

}  // namespace xbike::perf
