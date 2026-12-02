#include "xbike/app_core.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "xbike/cps_codec.h"
#include "xbike/csc_codec.h"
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
      coast_cfg_(config.coast),
      coast_(config.coast),
      activity_(config.activity),
      adv_(config.adv),
      trust_(config.trust),
      grip_(config.grip),
      buttons_(config.buttons),
      ui_(config.ui) {}

void AppCore::handle(const Event& e, CommandQueue& out) {
  const std::uint64_t now = e.ticks;
  if (state_ == DeviceState::LowBattery) return;  // System OFF: nothing runs any more
  // DECISION: the adapter sends Boot first; anything earlier has no configuration to run with.
  if (state_ == DeviceState::Booting && e.type != EventType::Boot) {
    ++pre_boot_events_;
    return;
  }
  now_ = now;
  if (state_ == DeviceState::Booting) {
    on_boot(e.boot, now, out);
  } else {
    dispatch(e, now, out);
  }
  if (state_ == DeviceState::LowBattery) return;  // shut down while handling this event
  // After the event's own commands, so CSC stays first. The timer before the display: a queue too
  // small for both keeps the wake-ups (the display catches up with a later event).
  refresh_ui(now, out);
  if (request_bootloader(out)) return;  // last of all: the chip resets, no timer needed
  update_timer(out);
  sync_grip_power(out);
  display_.flush(ui_.view(), out);  // during a restart request_bootloader() darkens it again
}

void AppCore::dispatch(const Event& e, std::uint64_t now, CommandQueue& out) {
  switch (e.type) {
    case EventType::ReedEdge:
      on_reed(e.reed, now, out);  // first, always: nothing may stop cadence
      break;
    case EventType::Tick:
      on_tick(e.tick, now, out);
      break;
    case EventType::ButtonEdge:
      on_button(e.button, now, out);
      break;
    case EventType::GripEdge:
      on_grip(e.grip, now);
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
}

// ---- boot -----------------------------------------------------------------------------------

void AppCore::on_boot(const Boot& b, std::uint64_t now, CommandQueue& out) {
  matter_enabled_ = b.matter_enabled;
  const std::uint8_t ppr = b.pulses_per_rev == 0 ? std::uint8_t{1} : b.pulses_per_rev;
  crank_ = Crank(ppr);
  coast_cfg_.pulses_per_rev = ppr;
  coast_.reset(coast_cfg_);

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
  // E10, 5.6: a device that starts already below 3.50 V signals WARNING like one that falls below it.
  // DECISION: the boot counts as a transition from OK for the signal only: the red blinks replace the
  // green boot flash (a later pattern would cut it short, and the blinks show the boot as well), and no
  // BatteryState record is written, because the journal records changes and the Boot record already
  // holds the voltage. The UI raises LOW BATTERY at the first wake from the status (ui_model).
  out.push(Command::of(Led{battery_state_ == BatteryState::OK ? LedPattern::BootFlash : LedPattern::BatteryWarning}));
  ui_boot(b);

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
  report_battery_status(b.usb_present, b.charging, out);
  service_flash(now, out);
  home_boot(out);
  battery_due_ = now + cfg_.battery_period_idle_ticks;
}

// ---- reed -----------------------------------------------------------------------------------

void AppCore::on_reed(const ReedEdge& r, std::uint64_t now, CommandQueue& out) {
  if (!debounce_.on_edge(r.closed, now)) return;
  ++accepted_pulses_;
  const bool revolution = crank_.on_pulse(now);
  if (revolution) cadence_.on_revolution(now);
  coast_.on_pulse(now);
  const ActivityEvent a = activity_.on_pulse(now);
  if (a == ActivityEvent::BecameIdle) became_idle(now, out);
  if (activity_.state() == ActivityState::Active && state_ != DeviceState::Active) became_active(now, out);
  // 5.4: a completed revolution goes on the screen in this handle (refresh_ui, then one frame at most, none when
  // the numbers did not change), not with the next Tick up to a second later. So revolution 2 already shows a
  // cadence. Only the screen: the notifications, the clamp journal and the trust machine's power samples stay
  // with the 1 Hz Tick (notify()).
  if (revolution && state_ == DeviceState::Active) show_ride(ride_values(now));
  display_.note(ui_.on_pulse(now));  // a pedal turn wakes the display and keeps it on (3.4.1)
}

void AppCore::became_active(std::uint64_t now, CommandQueue& out) {
  state_ = DeviceState::Active;
  out.push(Command::of(ArmTick{true}));  // first: without ticks there are no notifications
  apply_adv(adv_.on_activity_started(now), out);
  out.push(Command::of(SampleBattery{}));
  battery_due_ = now + cfg_.battery_period_active_ticks;
  display_.note(ui_.on_activity(ActivityEvent::BecameActive, now));  // the LEVEL? prompt
}

void AppCore::became_idle(std::uint64_t now, CommandQueue& out) {
  state_ = DeviceState::Idle;
  const AdvUpdate u = adv_.on_activity_stopped(now);
  if (u.disconnect_all) out.push(Command::of(DisconnectAll{}));
  apply_adv(u, out);
  out.push(Command::of(ArmTick{false}));
  battery_due_ = now + cfg_.battery_period_idle_ticks;
  ride_rpm_ = 0;
  ride_watts_ = 0;
  grip_.reset();  // the board goes off (sync_grip_power): the hold is forgotten, the cooldown kept
  display_.note(ui_.on_activity(ActivityEvent::BecameIdle, now));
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

void AppCore::on_tick(const Tick& t, std::uint64_t now, CommandQueue& out) {
  if (activity_.poll(now) == ActivityEvent::BecameIdle) became_idle(now, out);
  grip_.poll(now);  // a release: nothing to show (a celebration only ever comes from an edge)
  // Only the 1 Hz Tick notifies: a deadline Tick (buttons, display) in between must not add one.
  if (state_ == DeviceState::Active && t.kind == TickKind::Periodic) {
    notify(now, out);
    apply_adv(adv_.poll(now), out);
  }
  poll_coast(now, out);
  service_battery_schedule(now, out);
  service_flash(now, out);
}

// What the ride screen shows at `now`, and what the 1 Hz notification sends: the cadence (with the predictive
// decay of Cadence), and the power of the level in use when watts are allowed (0 otherwise, and in safe mode, 5.7).
// No side effects: the one computation for both paths.
AppCore::RideValues AppCore::ride_values(std::uint64_t now) const {
  RideValues v;
  v.rpm = cadence_.rpm(now);
  if (!safe_mode_ && trust_.watts_allowed()) v.watts = power_watts(trust_.level(), v.rpm);
  return v;
}

void AppCore::show_ride(const RideValues& v) {
  ride_rpm_ = static_cast<std::uint16_t>(std::lround(v.rpm));  // cadence gives at most 250 rpm
  ride_watts_ = v.watts;
}

void AppCore::notify(std::uint64_t now, CommandQueue& out) {
  // CSC first, so that it is the command least likely to meet a full queue.
  if (any_subscriber(false)) {
    out.push(Command::of(NotifyCsc{encode_csc_measurement(crank_.revolutions(), crank_.last_event_time())}));
  }
  const RideValues v = ride_values(now);
  show_ride(v);  // the decay: a revolution that is late lowers the cadence shown here
  // DECISION: the clamp journal and the trust machine's power sample (P8) are fed here only, once per Tick as
  // before, never per revolution: P8 times its 30 s and its 5 s sample gap from these samples, and one sample per
  // revolution would start and restart its timer at other moments (and journal PowerClampHigh at other times).
  if (v.rpm > static_cast<float>(cfg_.clamp_warn_rpm)) {
    if (!clamp_logged_) log(JournalType::PowerClampHigh, 0, static_cast<std::uint16_t>(v.rpm), now, out);
    clamp_logged_ = true;
  } else {
    clamp_logged_ = false;
  }
  if (safe_mode_) return;  // 5.7: cadence only
  const bool cps = any_subscriber(true);
  if (trust_.watts_allowed()) {
    trust_changed(trust_.on_power_sample(v.watts, now), now, out);  // P8 may end the watts here
    if (trust_.watts_allowed() && cps) {
      out.push(Command::of(NotifyCps{
          encode_cps_measurement(v.watts, crank_.revolutions(), crank_.last_event_time()),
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

// The fit runs in steps of at most coast_evals_per_step evaluations, one per Tick (next_deadline()
// asks for the next one), so no single event waits for the whole fit (5.3, "the coast check in
// steps"). Events between the steps are handled as usual. DECISION: a pulse arriving meanwhile
// (pedalling resumed) does not stop the fit: the coast it judges is already captured and complete.
// A rider decision that sets the level (rider_level: a step, a confirmation in CONFLICT, a level from
// Home) drops it (P11, as for a coast in progress); a confirmation of the level already trusted does
// not (confirm_level, P13). System OFF drops it (nothing runs any more), so does the bootloader (reset).
void AppCore::poll_coast(std::uint64_t now, CommandQueue& out) {
  const std::optional<CoastResult> r = coast_.poll(now, cfg_.coast_evals_per_step);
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

// ---- BLE ------------------------------------------------------------------------------------

AppCore::Link* AppCore::find_link(std::uint16_t conn) {
  for (Link& l : links_) {
    if (l.used && l.conn == conn) return &l;
  }
  return nullptr;
}

bool AppCore::any_link() const {
  for (const Link& l : links_) {
    if (l.used) return true;
  }
  return false;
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

// ---- grips (FW3.14) -------------------------------------------------------------------------

// Only while ACTIVE: the board is powered then, and an edge from before the power went off, or a line floating
// with the board off, is no touch. Nothing here is journaled or sent.
void AppCore::on_grip(const GripEdge& g, std::uint64_t now) {
  if (state_ != DeviceState::Active) return;
  if (!grip_.on_edge(g.low, now).celebrate) return;
  const UiResult r = ui_.on_celebrate(now);
  display_.note(r);
  if (r.celebration_started) grip_.celebrated(now);  // the cooldown starts only for one shown
}

// The board is powered exactly while ACTIVE. A command that did not fit the queue is sent again with the next event.
void AppCore::sync_grip_power(CommandQueue& out) {
  const bool want = state_ == DeviceState::Active;
  if (want != grip_told_ && out.push(Command::of(GripPower{want}))) grip_told_ = want;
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
  // Before a possible shutdown below, so a central sees the critical state before the link drops.
  report_battery_status(b.usb_present, b.charging, out);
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

void AppCore::report_battery_status(bool usb_present, bool charging, CommandQueue& out) {
  // Same rule as the thresholds: the charger's status alone also means external power (E2).
  const SetBatteryStatus s{usb_present || charging, charging, battery_.state()};
  if (status_reported_ && s.external_power == reported_status_.external_power &&
      s.charging == reported_status_.charging && s.state == reported_status_.state) {
    return;
  }
  status_reported_ = true;
  reported_status_ = s;
  out.push(Command::of(s));
}

void AppCore::shut_down(std::uint64_t now, CommandQueue& out) {
  if (any_link()) out.push(Command::of(DisconnectAll{}));
  if (adv_.mode() != AdvMode::Off) out.push(Command::of(AdvStop{}));
  log(JournalType::LowBatteryShutdown, 0, battery_.millivolts(), now, out);
  if (state_ == DeviceState::Active) out.push(Command::of(ArmTick{false}));
  if (grip_told_ && out.push(Command::of(GripPower{false}))) grip_told_ = false;  // the board draws from 3V3 too
  display_.power_off(out);  // E11, D14: the panel must not stay lit from the 3V3 rail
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
    if (level_journal_pending_) {  // the button steps have settled: one record for all of them
      level_journal_pending_ = false;
      log(JournalType::LevelSet, level_to_persist_, static_cast<std::uint16_t>(LevelSetOrigin::Button), now, out);
    }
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
  // A restart that did not fit the command queue is retried with the very next Tick (the queue is
  // empty then: a deadline Tick has no commands of its own before it).
  if (bootloader_pending_) return now_;
  std::uint64_t d = ui_deadline();
  if (coast_.busy()) d = std::min(d, add_sat(now_, cfg_.coast_step_gap_ticks));
  // The grips' release, only while a celebration could be shown: never while IDLE (the board is off and GripTouch
  // reset) or with the display off. GripTouch works out a missed release at the next edge anyway.
  if (state_ == DeviceState::Active && ui_.view().screen != UiScreen::Off) {
    const std::uint64_t g = grip_.ticks_until_deadline(now_);
    if (g != kNoDeadline) d = std::min(d, add_sat(now_, g));
  }
  if (state_ != DeviceState::Idle) return d;  // ACTIVE: the 1 Hz Tick serves battery and flash
  if (battery_due_ < d) d = battery_due_;
  // A level write that is due but blocked waits for a battery sample, not for a timer.
  if (level_pending_ && level_due_ > now_ && level_due_ < d) d = level_due_;
  return d;
}

// DECISION: a deadline that moved later never re-arms the timer (pedalling pushes the display's
// timeout on with every pulse): the armed Tick comes, finds nothing due and arms the next one. So
// the timer is armed only for a sooner deadline, or once the armed one has fired (or its Tick was
// lost: its time has passed). ArmTimer is remembered only once it fitted in the queue.
// While ACTIVE the 1 Hz Tick looks again within a second, so only what falls due before it needs
// the timer.
// A step Tick of a coast fit that has ended or was dropped is not waited for: it is replaced by the
// next deadline, or cancelled.
void AppCore::update_timer(CommandQueue& out) {
  std::uint64_t d = next_deadline();
  if (state_ == DeviceState::Active && d != kNoDeadline && d - now_ >= kTicksPerSecond) d = kNoDeadline;
  const bool stale_step = armed_for_coast_ && !coast_.busy() && armed_deadline_ > now_;
  if (!stale_step && armed_deadline_ > now_ && armed_deadline_ <= d) return;  // the armed Tick comes first
  if (d == kNoDeadline) {
    if (stale_step && !out.push(Command::of(ArmTimer{kNoDeadline}))) return;  // retried with the next event
    armed_deadline_ = kNoDeadline;
    armed_for_coast_ = false;
    return;
  }
  if (out.push(Command::of(ArmTimer{d > now_ ? d - now_ : 0}))) {
    armed_deadline_ = d;
    armed_for_coast_ = coast_.busy() && d == add_sat(now_, cfg_.coast_step_gap_ticks);
  }
}

}  // namespace xbike
