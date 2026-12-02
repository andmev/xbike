#pragma once
// AppCore: the single owner of device state (docs/firmware-architecture.md 3.1, 3.4).
// Event in -> commands out. No threads, no clock of its own, no allocation.
//
// Principle (section 1): nothing stops cadence. Every reed edge goes through debounce -> crank
// first, before any other logic, and while ACTIVE every periodic Tick emits a CSC notification to
// the subscribers as its first command, whatever the buttons, the display, Matter, Thread, level
// trust, the journal, the battery (until shutdown) or a full command queue do.
//
// The code is split by concern; all of it is this one class:
//   app_core.cpp       dispatch, boot, reed, ticks and notifications, BLE, battery, flash, timer
//   app_core_ui.cpp    buttons -> UiModel -> level decisions; the display (3.4.1, 5.3, 5.4)
//   app_core_home.cpp  the optional Apple Home track (appendix A)
//
// The grips (FW3.14): while ACTIVE the board is powered (GripPower) and its edges go to GripTouch; a celebration it
// calls for goes to the UI model, which shows it only on the ride screen; only one it started is confirmed back to
// GripTouch (celebrated()), so one that was not shown leaves the 10-minute cooldown alone. Nothing about the grips
// leaves the device: no Bluetooth field, no journal record. Edges while not ACTIVE are ignored; the ride's end resets
// GripTouch (its cooldown is kept).
#include <array>
#include <cstddef>
#include <cstdint>

#include "xbike/activity.h"
#include "xbike/adv_policy.h"
#include "xbike/app_events.h"
#include "xbike/battery.h"
#include "xbike/button.h"
#include "xbike/cadence.h"
#include "xbike/coast.h"
#include "xbike/crank.h"
#include "xbike/debounce.h"
#include "xbike/display_link.h"
#include "xbike/grip_touch.h"
#include "xbike/journal.h"
#include "xbike/level_trust.h"
#include "xbike/ticks.h"
#include "xbike/ui_model.h"

namespace xbike {

// What to send in Cycling Power while watts are not allowed (5.2 "watts unknown", experiment X3).
enum class CpsPolicy : std::uint8_t {
  Suppress,     // default: no CPS notification at all; cadence goes over CSC
  ZeroWatts,    // CPS with power 0 and no crank data (4 bytes)
  CadenceOnly,  // CPS with power 0 and the live crank data (8 bytes)
};

// All policy constants, defaults from the architecture document.
struct AppConfig {
  std::uint64_t debounce_dead_time_ticks = kDefaultDeadTimeTicks;          // 4, 5.1
  std::uint64_t cadence_stop_timeout_ticks = Cadence::kDefaultStopTimeout;  // 4
  ActivityConfig activity{};                                                // 3.4
  AdvConfig adv{};                                                          // 5.2
  LevelTrustConfig trust{};                                                 // 5.3, shadow mode on
  CoastConfig coast{};  // pulses_per_rev is replaced by Boot
  // The coast fit runs in steps (5.3, "the coast check in steps"): at most this many cost
  // evaluations per handled Tick (0 = the whole fit in one Tick, the behaviour before the steps),
  // the next step a Tick{Deadline} this long after the previous one. 416 evaluations in all:
  // 52 steps of about 2.5 ms on the board (estimate), the result about 0.4 s after the stop is found.
  std::uint16_t coast_evals_per_step = 8;
  std::uint64_t coast_step_gap_ticks = kTicksPerSecond / 128;  // 7.8 ms: the app thread blocks in between
  ButtonConfig buttons{};                                                   // 3.4.1, 5.4
  GripConfig grip{};                                                        // FW3.13, FW3.14
  UiConfig ui{};                                                            // 3.4.1
  std::uint64_t level_persist_delay_ticks = 10ULL * kTicksPerSecond;        // 5.3, M5
  std::uint64_t battery_period_active_ticks = 300ULL * kTicksPerSecond;     // 3.4
  // DECISION: the document only gives the ACTIVE period. IDLE is sampled too (hourly), otherwise a
  // month of idle drain would never reach the 3.30 V shutdown or let deferred flash writes retry.
  std::uint64_t battery_period_idle_ticks = 3600ULL * kTicksPerSecond;
  std::uint16_t clamp_warn_rpm = 130;  // P3: journal PowerClampHigh when cadence exceeds the model
  CpsPolicy cps_policy = CpsPolicy::Suppress;
};

enum class DeviceState : std::uint8_t { Booting, Idle, Active, LowBattery };

class AppCore {
 public:
  static constexpr std::size_t kMaxLinks = 4;  // CONFIG_BT_MAX_CONN = 3, plus one spare

  explicit AppCore(const AppConfig& config = AppConfig{});

  void handle(const Event& e, CommandQueue& out);

  DeviceState state() const { return state_; }
  bool safe_mode() const { return safe_mode_; }
  bool matter_enabled() const { return matter_enabled_; }
  // The optional Home path runs (full build, not safe mode, Matter not failed). Power does not
  // depend on it: CPS goes out whenever the level is trusted and the device is not in safe mode.
  bool home_available() const { return matter_enabled_ && !safe_mode_ && !matter_failed_; }

  // The picture a DisplayFrame refers to. Valid until the next handle().
  const Framebuffer& framebuffer() const { return display_.framebuffer(); }
  const UiView& ui_view() const { return ui_.view(); }

  const LevelTrust& trust() const { return trust_; }
  const Journal& journal() const { return journal_; }
  const JournalBudget& journal_budget() const { return budget_; }
  const Battery& battery() const { return battery_; }
  const Crank& crank() const { return crank_; }
  const CoastDetector& coast() const { return coast_; }
  const CrashLoop& crash_loop() const { return crash_; }
  const GripTouch& grip() const { return grip_; }
  bool grip_powered() const { return grip_told_; }  // the board was last told on
  std::uint8_t persisted_level() const { return persisted_level_; }
  bool level_persist_pending() const { return level_pending_; }
  std::uint32_t events_before_boot() const { return pre_boot_events_; }
  std::uint32_t accepted_pulses() const { return accepted_pulses_; }

  // Absolute time of the next deadline that needs a Tick{Deadline}, as of the last event handled:
  // the buttons' and the display's own deadlines, the next step of a coast fit in progress, the grips' release
  // while ACTIVE with the display on, and while IDLE also the battery sample and a due level write (while ACTIVE
  // the 1 Hz Tick serves those).
  std::uint64_t next_deadline() const;

 private:
  struct Link {
    bool used = false;
    std::uint16_t conn = 0;
    bool csc = false;
    bool cps = false;
  };

  // ---- app_core.cpp -------------------------------------------------------------------------
  void dispatch(const Event& e, std::uint64_t now, CommandQueue& out);
  void on_boot(const Boot& b, std::uint64_t now, CommandQueue& out);
  void on_reed(const ReedEdge& r, std::uint64_t now, CommandQueue& out);
  void on_tick(const Tick& t, std::uint64_t now, CommandQueue& out);
  void on_connected(const BleConnected& c, std::uint64_t now, CommandQueue& out);
  void on_disconnected(const BleDisconnected& d, std::uint64_t now, CommandQueue& out);
  void on_subscribed(const BleSubscribed& s);
  void on_grip(const GripEdge& g, std::uint64_t now);
  void sync_grip_power(CommandQueue& out);
  void on_battery(const BatterySample& b, std::uint64_t now, CommandQueue& out);
  // SetBatteryStatus when the power state differs from the last one sent (always at boot).
  void report_battery_status(bool usb_present, bool charging, CommandQueue& out);

  // The cadence and power of the ride screen (5.4), from a completed revolution or the 1 Hz Tick.
  struct RideValues {
    float rpm = 0.0F;
    std::uint16_t watts = 0;
  };
  RideValues ride_values(std::uint64_t now) const;
  void show_ride(const RideValues& v);
  void notify(std::uint64_t now, CommandQueue& out);
  void became_active(std::uint64_t now, CommandQueue& out);
  void became_idle(std::uint64_t now, CommandQueue& out);
  void apply_adv(const AdvUpdate& u, CommandQueue& out);
  void shut_down(std::uint64_t now, CommandQueue& out);
  void service_flash(std::uint64_t now, CommandQueue& out);
  void service_battery_schedule(std::uint64_t now, CommandQueue& out);
  void poll_coast(std::uint64_t now, CommandQueue& out);
  void trust_changed(const TrustChange& c, std::uint64_t now, CommandQueue& out);
  void schedule_level_persist(std::uint8_t level, std::uint64_t due);
  void log(JournalType type, std::uint8_t arg8, std::uint16_t arg16, std::uint64_t now, CommandQueue& out);
  void update_timer(CommandQueue& out);
  bool any_subscriber(bool cps) const;
  bool any_link() const;
  Link* find_link(std::uint16_t conn);

  // ---- app_core_ui.cpp ----------------------------------------------------------------------
  void ui_boot(const Boot& b);
  void on_button(const ButtonEdge& b, std::uint64_t now, CommandQueue& out);
  void ui_step(const UiResult& r, std::uint64_t now, CommandQueue& out);
  TrustChange rider_level(std::uint8_t level, LevelSetOrigin origin, std::uint64_t now, CommandQueue& out);
  void confirm_level(std::uint64_t now, CommandQueue& out);
  void refresh_ui(std::uint64_t now, CommandQueue& out);
  bool request_bootloader(CommandQueue& out);
  UiStatus ui_status() const;
  std::uint64_t ui_deadline() const;

  // ---- app_core_home.cpp --------------------------------------------------------------------
  void home_boot(CommandQueue& out);
  void on_setpoint(const HomeSetpointWritten& s, std::uint64_t now, CommandQueue& out);
  void on_mode(const HomeModeWritten& m, CommandQueue& out);
  void on_matter(const MatterState& m, std::uint64_t now, CommandQueue& out);
  void report_level(CommandQueue& out);

  AppConfig cfg_;
  Debounce debounce_;
  Crank crank_;
  Cadence cadence_;
  CoastConfig coast_cfg_;
  CoastDetector coast_;
  Activity activity_;
  AdvPolicy adv_;
  LevelTrust trust_;
  Battery battery_;
  Journal journal_;
  JournalBudget budget_;
  CrashLoop crash_;
  GripTouch grip_;
  Link links_[kMaxLinks] = {};

  DeviceState state_ = DeviceState::Booting;
  bool safe_mode_ = false;
  bool matter_enabled_ = false;
  bool matter_failed_ = false;
  std::uint32_t pre_boot_events_ = 0;
  std::uint32_t accepted_pulses_ = 0;

  // Flash writes (level and crash history), deferred while battery forbids them (5.6, E6).
  bool level_pending_ = false;
  std::uint8_t level_to_persist_ = 0;
  std::uint64_t level_due_ = 0;
  std::uint8_t persisted_level_ = 0;
  bool level_journal_pending_ = false;  // a button change, journaled once it settles
  bool crash_pending_ = false;
  bool deferral_logged_ = false;

  std::uint64_t battery_due_ = 0;
  int reported_percent_ = -1;
  bool status_reported_ = false;        // a SetBatteryStatus went out (boot)
  SetBatteryStatus reported_status_{};  // the last one
  BatteryState battery_state_ = BatteryState::OK;
  bool clamp_logged_ = false;
  bool grip_told_ = false;  // the last GripPower sent said on (the adapter starts with the board off)
  std::uint64_t armed_deadline_ = kNoDeadline;
  bool armed_for_coast_ = false;  // the armed deadline is the next step of a coast fit
  std::uint64_t now_ = 0;  // time of the event being handled

  // The rider interface (app_core_ui.cpp).
  Buttons buttons_;
  UiModel ui_;
  DisplayLink display_;
  std::uint16_t ride_rpm_ = 0;    // cadence and power the ride screen shows (5.4): set by each completed
  std::uint16_t ride_watts_ = 0;  // revolution while ACTIVE and by each 1 Hz Tick (the decay)
  bool bootloader_pending_ = false;
  std::array<char, 16> fw_version_{};
  std::uint16_t address_tail_ = 0;
  std::uint8_t reset_reason_ = 0;
};

}  // namespace xbike
