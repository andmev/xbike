#pragma once
// AppCore: the single owner of device state (docs/firmware-architecture.md 3.1, 3.4).
// Event in -> commands out. No threads, no clock of its own, no allocation.
//
// Principle (section 1): nothing stops cadence. Every reed edge goes through debounce -> crank
// first, before any other logic, and while ACTIVE every Tick emits a CSC notification to the
// subscribers, whatever Matter, Thread, level trust, the journal, the battery (until shutdown) or
// a full command queue do.
#include <cstddef>
#include <cstdint>

#include "xbike/activity.h"
#include "xbike/adv_policy.h"
#include "xbike/app_events.h"
#include "xbike/battery.h"
#include "xbike/cadence.h"
#include "xbike/coast.h"
#include "xbike/crank.h"
#include "xbike/debounce.h"
#include "xbike/journal.h"
#include "xbike/level_trust.h"
#include "xbike/ticks.h"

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

  const LevelTrust& trust() const { return trust_; }
  const Journal& journal() const { return journal_; }
  const JournalBudget& journal_budget() const { return budget_; }
  const Battery& battery() const { return battery_; }
  const Crank& crank() const { return crank_; }
  const CrashLoop& crash_loop() const { return crash_; }
  std::uint8_t persisted_level() const { return persisted_level_; }
  bool level_persist_pending() const { return level_pending_; }
  std::uint32_t events_before_boot() const { return pre_boot_events_; }
  std::uint32_t accepted_pulses() const { return accepted_pulses_; }

  // Absolute time of the next deadline that needs a Tick while IDLE (battery sample or a due
  // level write), as of the last event handled.
  std::uint64_t next_deadline() const;

 private:
  struct Link {
    bool used = false;
    std::uint16_t conn = 0;
    bool csc = false;
    bool cps = false;
  };

  void on_boot(const Boot& b, std::uint64_t now, CommandQueue& out);
  void on_reed(const ReedEdge& r, std::uint64_t now, CommandQueue& out);
  void on_tick(std::uint64_t now, CommandQueue& out);
  void on_setpoint(const HomeSetpointWritten& s, std::uint64_t now, CommandQueue& out);
  void on_mode(const HomeModeWritten& m, CommandQueue& out);
  void on_connected(const BleConnected& c, std::uint64_t now, CommandQueue& out);
  void on_disconnected(const BleDisconnected& d, std::uint64_t now, CommandQueue& out);
  void on_subscribed(const BleSubscribed& s);
  void on_battery(const BatterySample& b, std::uint64_t now, CommandQueue& out);
  void on_matter(const MatterState& m, std::uint64_t now, CommandQueue& out);

  void notify(std::uint64_t now, CommandQueue& out);
  void became_active(std::uint64_t now, CommandQueue& out);
  void became_idle(std::uint64_t now, CommandQueue& out);
  void apply_adv(const AdvUpdate& u, CommandQueue& out);
  void shut_down(std::uint64_t now, CommandQueue& out);
  void service_flash(std::uint64_t now, CommandQueue& out);
  void service_battery_schedule(std::uint64_t now, CommandQueue& out);
  void poll_coast(std::uint64_t now, CommandQueue& out);
  void trust_changed(const TrustChange& c, std::uint64_t now, CommandQueue& out);
  void report_level(CommandQueue& out);
  void schedule_level_persist(std::uint8_t level, std::uint64_t due);
  void log(JournalType type, std::uint8_t arg8, std::uint16_t arg16, std::uint64_t now, CommandQueue& out);
  void update_timer(CommandQueue& out);
  bool any_subscriber(bool cps) const;
  Link* find_link(std::uint16_t conn);

  AppConfig cfg_;
  Debounce debounce_;
  Crank crank_;
  Cadence cadence_;
  CoastDetector coast_;
  Activity activity_;
  AdvPolicy adv_;
  LevelTrust trust_;
  Battery battery_;
  Journal journal_;
  JournalBudget budget_;
  CrashLoop crash_;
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
  bool crash_pending_ = false;
  bool deferral_logged_ = false;

  std::uint64_t battery_due_ = 0;
  int reported_percent_ = -1;
  BatteryState battery_state_ = BatteryState::OK;
  bool clamp_logged_ = false;
  std::uint64_t armed_deadline_ = kNoDeadline;
  std::uint64_t now_ = 0;  // time of the event being handled
};

}  // namespace xbike
