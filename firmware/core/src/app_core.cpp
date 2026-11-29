#include "xbike/app_core.h"

#include <optional>

#include "xbike/cps_codec.h"
#include "xbike/csc_codec.h"
#include "xbike/home_level_map.h"
#include "xbike/power_model.h"

namespace xbike {

namespace {

bool valid_level(std::uint8_t level) { return level >= kMinLevel && level <= kMaxLevel; }

// DECISION: only watchdog and fault resets are crashes. The RESET button (including the
// "5 slow RESETs" Matter reset gesture, architecture appendix A.3), our own clean reboot,
// power-on and System OFF wake-up clear the streak; otherwise the reset gesture itself would trip safe mode.
bool abnormal(ResetReason r) { return r == ResetReason::Watchdog || r == ResetReason::Fault; }

TrustCoastKind trust_kind(CoastKind k) {
  switch (k) {
    case CoastKind::kEstimate:
      return TrustCoastKind::Estimate;
    case CoastKind::kHeavyOnly:
      return TrustCoastKind::HeavyOnly;
    case CoastKind::kNone:
      break;
  }
  return TrustCoastKind::NoEstimate;
}

}  // namespace

AppCore::AppCore(const AppConfig& config)
    : cfg_(config),
      debounce_(config.debounce_dead_time_ticks),
      cadence_(config.cadence_stop_timeout_ticks),
      coast_(config.coast),
      activity_(config.activity),
      adv_(config.adv),
      trust_(config.trust) {}

void AppCore::handle(const Event& e, CommandQueue& out) {
  const std::uint64_t now = e.ticks;
  if (state_ == DeviceState::LowBattery) return;  // System OFF: nothing runs any more
  if (state_ == DeviceState::Booting) {
    // DECISION: the adapter sends Boot first; anything earlier has no configuration to run with.
    if (e.type == EventType::Boot) {
      now_ = now;
      on_boot(e.boot, now, out);
      update_timer(out);
    } else {
      ++pre_boot_events_;
    }
    return;
  }
  now_ = now;
  switch (e.type) {
    case EventType::ReedEdge:
      on_reed(e.reed, now, out);  // first, always: nothing may stop cadence
      break;
    case EventType::Tick:
      on_tick(now, out);
      break;
    case EventType::HomeSetpointWritten:
      on_setpoint(e.setpoint, now, out);
      break;
    case EventType::HomeModeWritten:
      on_mode(e.mode, out);
      break;
    case EventType::BleConnected:
      on_connected(e.connected, now, out);
      break;
    case EventType::BleDisconnected:
      on_disconnected(e.disconnected, now, out);
      break;
    case EventType::BleSubscribed:
      on_subscribed(e.subscribed);
      break;
    case EventType::BatterySample:
      on_battery(e.battery, now, out);
      break;
    case EventType::ThreadState:
      log(JournalType::ThreadState, static_cast<std::uint8_t>(e.thread.link), 0, now, out);
      break;
    case EventType::MatterState:
      on_matter(e.matter, now, out);
      break;
    case EventType::Boot:
      break;  // DECISION: a second Boot without a reset is an adapter bug; ignored
  }
  update_timer(out);
}

// ---- boot -----------------------------------------------------------------------------------

void AppCore::on_boot(const Boot& b, std::uint64_t now, CommandQueue& out) {
  matter_enabled_ = b.matter_enabled;
  const std::uint8_t ppr = b.pulses_per_rev == 0 ? std::uint8_t{1} : b.pulses_per_rev;
  crank_ = Crank(ppr);
  CoastConfig coast_cfg = cfg_.coast;
  coast_cfg.pulses_per_rev = ppr;
  coast_ = CoastDetector(coast_cfg);

  if (b.journal_bytes != nullptr) journal_.deserialize(b.journal_bytes, b.journal_len);
  budget_.set_suppressed(b.journal_suppressed);

  const bool on_usb = b.usb_present || b.charging;
  battery_.on_sample(b.battery_mv, on_usb);
  battery_state_ = battery_.state();

  // 5.6: measure first, radio later. Below 3.30 V go straight to System OFF.
  if (!Battery::boot_voltage_ok(b.battery_mv) && !on_usb) {
    journal_.append(JournalType::Boot, static_cast<std::uint8_t>(b.reset_reason), b.battery_mv, now);
    journal_.append(JournalType::LowBatteryShutdown, 0, b.battery_mv, now);
    out.push(Command::of(EnterLowBattery{}));
    state_ = DeviceState::LowBattery;
    return;
  }
  state_ = DeviceState::Idle;
  out.push(Command::of(Led{LedPattern::BootFlash}));

  // Crash loop (5.7, S2).
  const std::size_t n = b.crash_count < CrashLoop::kResets ? b.crash_count : CrashLoop::kResets;
  crash_.restore(b.crash_uptimes, n);
  if (abnormal(b.reset_reason)) {
    crash_.record_abnormal_reset(b.previous_uptime_s);
  } else {
    crash_.record_clean_reset();
  }
  crash_pending_ = crash_.count() != n;
  for (std::size_t i = 0; i < crash_.count() && !crash_pending_; ++i) {
    crash_pending_ = crash_.uptime_at(i) != b.crash_uptimes[i];
  }
  safe_mode_ = crash_.should_enter_safe_mode();

  log(JournalType::Boot, static_cast<std::uint8_t>(b.reset_reason), b.battery_mv, now, out);
  if (b.reset_reason == ResetReason::Watchdog) log(JournalType::WatchdogReset, 0, 0, now, out);
  if (b.fault_valid) {
    JournalArgs a[kCrashFingerprintRecords];
    pack_crash_fingerprint(CrashFingerprint{b.fault_pc, b.fault_lr, b.fault_reason}, a);
    log(JournalType::CrashPc, a[0].arg8, a[0].arg16, now, out);
    log(JournalType::CrashLr, a[1].arg8, a[1].arg16, now, out);
    log(JournalType::CrashFaultHigh, a[2].arg8, a[2].arg16, now, out);
  }
  if (b.store_flags != 0) log(JournalType::SettingsProblem, b.store_flags, 0, now, out);
  if (safe_mode_) log(JournalType::SafeModeEntered, static_cast<std::uint8_t>(crash_.count()), 0, now, out);

  const std::uint8_t restored = valid_level(b.restored_level) ? b.restored_level : std::uint8_t{0};
  trust_.on_boot(restored);
  persisted_level_ = restored;
  level_to_persist_ = restored;

  // BLE side first (architecture appendix A.2 start order): the battery level for the Battery Service.
  reported_percent_ = battery_.percent();
  out.push(Command::of(SetBatteryLevel{static_cast<std::uint8_t>(reported_percent_)}));
  service_flash(now, out);

  if (home_available()) {
    out.push(Command::of(StartMatter{}));
    if (trust_.level() != 0) {  // M4: the stored level is what Home shows after a reboot
      report_level(out);
      out.push(Command::of(ReportHomeMode{kHomeModeHeat}));
    }
  }
  battery_due_ = now + cfg_.battery_period_idle_ticks;
}

// ---- reed -----------------------------------------------------------------------------------

void AppCore::on_reed(const ReedEdge& r, std::uint64_t now, CommandQueue& out) {
  if (!debounce_.on_edge(r.closed, now)) return;
  ++accepted_pulses_;
  if (crank_.on_pulse(now)) cadence_.on_revolution(now);
  coast_.on_pulse(now);
  const ActivityEvent a = activity_.on_pulse(now);
  if (a == ActivityEvent::BecameIdle) became_idle(now, out);
  if (activity_.state() == ActivityState::Active && state_ != DeviceState::Active) became_active(now, out);
}

void AppCore::became_active(std::uint64_t now, CommandQueue& out) {
  state_ = DeviceState::Active;
  out.push(Command::of(ArmTick{true}));  // first: without ticks there are no notifications
  apply_adv(adv_.on_activity_started(now), out);
  out.push(Command::of(SampleBattery{}));
  battery_due_ = now + cfg_.battery_period_active_ticks;
  if (armed_deadline_ != kNoDeadline) out.push(Command::of(ArmTimer{kNoDeadline}));
  armed_deadline_ = kNoDeadline;
}

void AppCore::became_idle(std::uint64_t now, CommandQueue& out) {
  state_ = DeviceState::Idle;
  const AdvUpdate u = adv_.on_activity_stopped(now);
  if (u.disconnect_all) out.push(Command::of(DisconnectAll{}));
  apply_adv(u, out);
  out.push(Command::of(ArmTick{false}));
  battery_due_ = now + cfg_.battery_period_idle_ticks;
}

void AppCore::apply_adv(const AdvUpdate& u, CommandQueue& out) {
  if (!u.changed) return;
  if (u.mode == AdvMode::Off) {
    out.push(Command::of(AdvStop{}));
  } else {
    out.push(Command::of(AdvStart{u.interval_units}));
  }
}

// ---- tick -----------------------------------------------------------------------------------

void AppCore::on_tick(std::uint64_t now, CommandQueue& out) {
  if (activity_.poll(now) == ActivityEvent::BecameIdle) became_idle(now, out);
  if (state_ == DeviceState::Active) {
    notify(now, out);
    apply_adv(adv_.poll(now), out);
  }
  poll_coast(now, out);
  service_battery_schedule(now, out);
  service_flash(now, out);
}

void AppCore::notify(std::uint64_t now, CommandQueue& out) {
  // CSC first, so that it is the command least likely to meet a full queue.
  if (any_subscriber(false)) {
    out.push(Command::of(NotifyCsc{encode_csc_measurement(crank_.revolutions(), crank_.last_event_time())}));
  }
  const float rpm = cadence_.rpm(now);
  if (rpm > static_cast<float>(cfg_.clamp_warn_rpm)) {
    if (!clamp_logged_) log(JournalType::PowerClampHigh, 0, static_cast<std::uint16_t>(rpm), now, out);
    clamp_logged_ = true;
  } else {
    clamp_logged_ = false;
  }
  if (!home_available()) return;  // ble_only, safe mode, Matter failed: never CPS
  const bool cps = any_subscriber(true);
  if (trust_.watts_allowed()) {
    const std::uint16_t watts = power_watts(trust_.level(), rpm);
    trust_changed(trust_.on_power_sample(watts, now), now, out);  // P8 may end the watts here
    if (trust_.watts_allowed() && cps) {
      out.push(Command::of(NotifyCps{
          encode_cps_measurement(watts, crank_.revolutions(), crank_.last_event_time()),
          static_cast<std::uint8_t>(kCpsMeasurementSize)}));
    }
    return;
  }
  if (!cps) return;
  switch (cfg_.cps_policy) {
    case CpsPolicy::ZeroWatts:
      out.push(Command::of(NotifyCps{{}, static_cast<std::uint8_t>(kCpsPowerOnlySize)}));
      break;
    case CpsPolicy::CadenceOnly:
      out.push(Command::of(NotifyCps{encode_cps_measurement(0, crank_.revolutions(), crank_.last_event_time()),
                                     static_cast<std::uint8_t>(kCpsMeasurementSize)}));
      break;
    case CpsPolicy::Suppress:
      break;
  }
}

void AppCore::poll_coast(std::uint64_t now, CommandQueue& out) {
  const std::optional<CoastResult> r = coast_.poll(now);
  if (!r) return;
  // DECISION: a refused coast has no level, so its level byte carries the CoastReason instead
  // (kind 0 tells the reader which). Every result is journaled: the data for tuning (FW4).
  const std::uint8_t level_or_reason =
      r->kind == CoastKind::kNone ? static_cast<std::uint8_t>(r->reason) : r->level;
  log(JournalType::CoastEstimate, trust_.level(),
      pack_coast_estimate(level_or_reason, static_cast<std::uint8_t>(r->kind), r->intervals_used), now, out);
  trust_changed(trust_.on_coast_result(trust_kind(r->kind), r->level, now), now, out);
}

void AppCore::trust_changed(const TrustChange& c, std::uint64_t now, CommandQueue& out) {
  if (!c.state_changed) return;
  log(JournalType::TrustStateChanged, static_cast<std::uint8_t>(trust_.state()),
      static_cast<std::uint16_t>(trust_.last_conflict_reason()), now, out);
}

// ---- Home -----------------------------------------------------------------------------------

void AppCore::on_setpoint(const HomeSetpointWritten& s, std::uint64_t now, CommandQueue& out) {
  if (!home_available()) return;
  // Our own write-back echoing from Home (5.3, M11): not a rider decision, nothing to answer.
  if (s.source == LevelSource::Device) return;
  const SetpointResult r = level_from_setpoint(s.centi_degrees);
  const TrustChange c = trust_.on_level_set(r.level, LevelSource::Home, now);
  if (r.write_back) out.push(Command::of(ReportHomeSetpoint{r.report_setpoint}));
  if (c.level_changed) {
    out.push(Command::of(ReportHomeLocalTemperature{local_temperature_for_level(r.level)}));
    schedule_level_persist(r.level, now + cfg_.level_persist_delay_ticks);
  }
  log(JournalType::LevelSet, r.level, static_cast<std::uint16_t>(LevelSource::Home), now, out);
  trust_changed(c, now, out);
}

void AppCore::on_mode(const HomeModeWritten& m, CommandQueue& out) {
  if (!home_available()) return;
  const SystemModeResult r = on_system_mode_write(m.mode);
  if (r.write_back) out.push(Command::of(ReportHomeMode{r.report_mode}));
}

void AppCore::report_level(CommandQueue& out) {
  out.push(Command::of(ReportHomeSetpoint{setpoint_from_level(trust_.level())}));
  out.push(Command::of(ReportHomeLocalTemperature{local_temperature_for_level(trust_.level())}));
}

void AppCore::on_matter(const MatterState& m, std::uint64_t now, CommandQueue& out) {
  log(JournalType::MatterState, static_cast<std::uint8_t>(m.phase), 0, now, out);
  if (!home_available()) return;  // Matter is not ours to follow in ble_only / safe mode
  if (m.phase == MatterPhase::InitFailed) {
    matter_failed_ = true;  // M12: run as ble_only
  } else if (m.phase == MatterPhase::FactoryReset) {
    // 7.3 M7 + 5.3: after a Matter reset the state is NO_LEVEL. The stored level is erased at
    // once (no 10 s wait): the stack reboots right after a factory reset.
    trust_changed(trust_.on_boot(0), now, out);
    schedule_level_persist(0, now);
    service_flash(now, out);
  }
}

// ---- BLE ------------------------------------------------------------------------------------

AppCore::Link* AppCore::find_link(std::uint16_t conn) {
  for (Link& l : links_) {
    if (l.used && l.conn == conn) return &l;
  }
  return nullptr;
}

bool AppCore::any_subscriber(bool cps) const {
  for (const Link& l : links_) {
    if (l.used && (cps ? l.cps : l.csc)) return true;
  }
  return false;
}

void AppCore::on_connected(const BleConnected& c, std::uint64_t now, CommandQueue& out) {
  if (find_link(c.conn) != nullptr) return;
  for (Link& l : links_) {
    if (!l.used) {
      l = Link{true, c.conn, false, false};
      apply_adv(adv_.on_connected(now), out);
      return;
    }
  }
  // DECISION: more links than the stack allows (CONFIG_BT_MAX_CONN = 3) are not tracked.
}

void AppCore::on_disconnected(const BleDisconnected& d, std::uint64_t now, CommandQueue& out) {
  Link* l = find_link(d.conn);
  if (l == nullptr) return;
  *l = Link{};
  apply_adv(adv_.on_disconnected(now), out);
}

void AppCore::on_subscribed(const BleSubscribed& s) {
  Link* l = find_link(s.conn);
  if (l == nullptr) return;
  if (s.which == BleCharacteristic::Csc) l->csc = s.enabled;
  if (s.which == BleCharacteristic::Cps) l->cps = s.enabled;
}

// ---- battery --------------------------------------------------------------------------------

void AppCore::on_battery(const BatterySample& b, std::uint64_t now, CommandQueue& out) {
  // DECISION: USB present counts as charging for the thresholds (E2: on USB, no thresholds).
  battery_.on_sample(b.millivolts, b.charging || b.usb_present);
  const int pct = battery_.percent();
  if (pct != reported_percent_) {
    reported_percent_ = pct;
    out.push(Command::of(SetBatteryLevel{static_cast<std::uint8_t>(pct)}));
  }
  const BatteryState st = battery_.state();
  if (st != battery_state_) {
    log(JournalType::BatteryState, static_cast<std::uint8_t>(st), battery_.millivolts(), now, out);
    if (battery_state_ == BatteryState::OK) out.push(Command::of(Led{LedPattern::BatteryWarning}));
    if (st == BatteryState::OK) out.push(Command::of(Led{LedPattern::Off}));
    battery_state_ = st;
  }
  if (battery_.should_shut_down()) {
    shut_down(now, out);
    return;
  }
  service_flash(now, out);
}

void AppCore::shut_down(std::uint64_t now, CommandQueue& out) {
  bool links = false;
  for (const Link& l : links_) links = links || l.used;
  if (links) out.push(Command::of(DisconnectAll{}));
  if (adv_.mode() != AdvMode::Off) out.push(Command::of(AdvStop{}));
  log(JournalType::LowBatteryShutdown, 0, battery_.millivolts(), now, out);
  if (state_ == DeviceState::Active) out.push(Command::of(ArmTick{false}));
  out.push(Command::of(EnterLowBattery{}));
  state_ = DeviceState::LowBattery;
}

void AppCore::service_battery_schedule(std::uint64_t now, CommandQueue& out) {
  if (now < battery_due_) return;
  out.push(Command::of(SampleBattery{}));
  battery_due_ = now + (state_ == DeviceState::Active ? cfg_.battery_period_active_ticks
                                                      : cfg_.battery_period_idle_ticks);
}

// ---- flash ----------------------------------------------------------------------------------

void AppCore::schedule_level_persist(std::uint8_t level, std::uint64_t due) {
  level_pending_ = true;
  level_to_persist_ = level;
  level_due_ = due;
}

void AppCore::service_flash(std::uint64_t now, CommandQueue& out) {
  const bool allowed = battery_.flash_writes_allowed();
  bool blocked = false;
  if (crash_pending_) {
    if (allowed) {
      PersistCrashLoop p{};
      for (std::size_t i = 0; i < crash_.count(); ++i) p.uptimes[i] = crash_.uptime_at(i);
      p.count = static_cast<std::uint8_t>(crash_.count());
      out.push(Command::of(p));
      crash_pending_ = false;
    } else {
      blocked = true;
    }
  }
  if (level_pending_ && now >= level_due_) {
    if (level_to_persist_ == persisted_level_) {
      level_pending_ = false;  // back to the stored value: nothing to write (S9)
    } else if (allowed) {
      out.push(Command::of(PersistLevel{level_to_persist_}));
      persisted_level_ = level_to_persist_;
      level_pending_ = false;
    } else {
      blocked = true;
    }
  }
  if (blocked && !deferral_logged_) {
    deferral_logged_ = true;
    log(JournalType::FlashWriteDeferred, 0, battery_.millivolts(), now, out);
  }
  if (!blocked) deferral_logged_ = false;
}

void AppCore::log(JournalType type, std::uint8_t arg8, std::uint16_t arg16, std::uint64_t now, CommandQueue& out) {
  journal_.append(type, arg8, arg16, now);
  // DECISION: records made while flash writes are forbidden stay in RAM only (not retried).
  if (!battery_.flash_writes_allowed() || !budget_.allow(now)) return;
  out.push(Command::of(JournalPersist{journal_.at(journal_.size() - 1)}));
  // A new budget window: first say how many records the previous one kept out of flash. This costs
  // one write per window that had suppressed records, and only then.
  if (budget_.window_started() && budget_.suppressed() != 0) {
    const std::uint32_t n = budget_.take_suppressed();
    journal_.append(JournalType::JournalSuppressed, 0, static_cast<std::uint16_t>(n > 0xFFFF ? 0xFFFF : n), now);
    if (budget_.allow(now)) out.push(Command::of(JournalPersist{journal_.at(journal_.size() - 1)}));
  }
}

// ---- timer ----------------------------------------------------------------------------------

std::uint64_t AppCore::next_deadline() const {
  std::uint64_t d = battery_due_;
  // A level write that is due but blocked waits for a battery sample, not for a timer.
  if (level_pending_ && level_due_ > now_ && level_due_ < d) d = level_due_;
  return d;
}

void AppCore::update_timer(CommandQueue& out) {
  if (state_ != DeviceState::Idle) return;  // ACTIVE ticks every second anyway
  const std::uint64_t d = next_deadline();
  if (d == armed_deadline_) return;
  armed_deadline_ = d;
  out.push(Command::of(ArmTimer{d > now_ ? d - now_ : 0}));
}

}  // namespace xbike
