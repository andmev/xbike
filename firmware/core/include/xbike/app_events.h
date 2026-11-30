#pragma once
// Events into and commands out of AppCore (docs/firmware-architecture.md 3.1 rule 4, table 3.2).
//
// Both are plain tagged values: a type plus a union of trivially copyable payload structs, built
// with the `Event::of(ticks, payload)` / `Command::of(payload)` factories. Read only the member
// that matches `type`. No allocation anywhere: commands go into a caller-provided CommandQueue.
#include <array>
#include <cstddef>
#include <cstdint>

#include "xbike/battery.h"  // BatteryState
#include "xbike/button.h"   // ButtonId
#include "xbike/cps_codec.h"
#include "xbike/csc_codec.h"
#include "xbike/journal.h"
#include "xbike/level_trust.h"  // LevelSource
#include "xbike/ui_view.h"      // UiBrightness, the display commands

namespace xbike {

// ---------------------------------------------------------------------------------------------
// Events (adapter -> core). Every event carries its time in ticks of 1/32768 s since boot.

// Reset reasons as the adapter reads them from the chip (RESETREAS) and the fault handler.
enum class ResetReason : std::uint8_t {
  PowerOn = 0,   // cold start / battery connected
  Pin = 1,       // RESET button (also the "5 slow RESETs" gesture: never a crash)
  Software = 2,  // our own clean reboot (e.g. after a Matter factory reset)
  Watchdog = 3,  // the 60 s watchdog fired: abnormal
  Fault = 4,     // fault handler / lockup / stack overflow: abnormal
  WakeUp = 5,    // System OFF exit (USB or RESET after LOW_BATTERY)
  Unknown = 6,
};

enum class BleCharacteristic : std::uint8_t { Csc, Cps, Battery };

enum class ThreadLink : std::uint8_t { Detached, Attached };

enum class MatterPhase : std::uint8_t {
  Uncommissioned,
  Commissioning,
  Commissioned,
  FactoryReset,  // removed from Home / 5 slow RESETs: fabric data erased (7.3 M7)
  InitFailed,    // Matter stack did not start (7.3 M12): behave as ble_only
};

struct ReedEdge {
  bool closed;  // logical contact state (polarity translated by the adapter)
};
enum class TickKind : std::uint8_t {
  Periodic,  // the 1 Hz ArmTick timer: notifications are due
  Deadline,  // the one-shot ArmTimer: a deadline of the core (battery, flash, buttons, display)
};
struct Tick {
  TickKind kind;  // Tick{} is Periodic (no initializer: the payloads of the union stay trivial)
};
// The grip board's output `O` on D6 changed (FW3.14): `low` is the level read in the ISR. Only seen while the
// board is powered (GripPower); the core ignores it unless ACTIVE. Never leaves the device.
struct GripEdge {
  bool low;
};
// A raw edge of one button, as the pin changed (no debouncing: the core does it, 3.4.1).
struct ButtonEdge {
  ButtonId button;
  bool pressed;
};
struct HomeSetpointWritten {
  std::int16_t centi_degrees;  // OccupiedHeatingSetpoint
  LevelSource source;          // Device = echo of our own ReportHomeSetpoint
};
struct HomeModeWritten {
  std::uint8_t mode;  // Thermostat SystemMode
};
struct BleConnected {
  std::uint16_t conn;
};
struct BleDisconnected {
  std::uint16_t conn;
};
struct BleSubscribed {
  std::uint16_t conn;
  BleCharacteristic which;
  bool enabled;
};
struct BatterySample {
  std::uint16_t millivolts;
  bool usb_present;
  bool charging;
};
struct ThreadState {
  ThreadLink link;
};
struct MatterState {
  MatterPhase phase;
};
struct Boot {
  ResetReason reset_reason;
  std::uint32_t previous_uptime_s;  // how long the previous boot ran (retained RAM), for CrashLoop
  std::uint16_t battery_mv;         // measured before any radio starts (5.6)
  bool usb_present;
  bool charging;
  std::uint8_t restored_level;  // 0 = none stored
  // Persisted CrashLoop history, oldest first (PersistCrashLoop writes it).
  std::uint32_t crash_uptimes[CrashLoop::kResets];
  std::uint8_t crash_count;
  std::uint32_t journal_suppressed;  // persisted JournalBudget suppressed counter
  std::uint8_t store_flags;          // StoredState.flags: 1 corrupt, 2 schema mismatch, 4 mount failed
  // Crash fingerprint of the previous boot (pc, lr, Zephyr K_ERR_* reason); read only when fault_valid.
  bool fault_valid;
  std::uint32_t fault_pc;
  std::uint32_t fault_lr;
  std::uint32_t fault_reason;
  // Persisted journal bytes (Journal::serialize format). Only read during handle(Boot).
  const std::uint8_t* journal_bytes;
  std::size_t journal_len;
  // Build configuration.
  std::uint8_t pulses_per_rev;  // reed pulses per crank revolution (T0.5)
  bool matter_enabled;          // false = the `ble_only` build (3.5)
  // Buttons found pressed when the pins were first read, before any ButtonEdge (U15, U16).
  bool up_held;
  bool down_held;
  // Information screen. fw_version: NUL-terminated, only read during handle(Boot), nullptr = none.
  const char* fw_version;
  std::uint16_t address_tail;  // the last two bytes of the Bluetooth address, as it is printed
};

enum class EventType : std::uint8_t {
  ReedEdge,
  Tick,
  HomeSetpointWritten,
  HomeModeWritten,
  BleConnected,
  BleDisconnected,
  BleSubscribed,
  BatterySample,
  ThreadState,
  MatterState,
  Boot,
  ButtonEdge,
  GripEdge,  // appended (FW3.14): the values above stay as they were
};

struct Event {
  EventType type;
  std::uint64_t ticks;
  union {
    ReedEdge reed;
    Tick tick;
    HomeSetpointWritten setpoint;
    HomeModeWritten mode;
    BleConnected connected;
    BleDisconnected disconnected;
    BleSubscribed subscribed;
    BatterySample battery;
    ThreadState thread;
    MatterState matter;
    Boot boot;
    ButtonEdge button;
    GripEdge grip;
  };

  static Event of(std::uint64_t t, const ReedEdge& p) { Event e = make(EventType::ReedEdge, t); e.reed = p; return e; }
  static Event of(std::uint64_t t, const Tick& p) { Event e = make(EventType::Tick, t); e.tick = p; return e; }
  static Event of(std::uint64_t t, const HomeSetpointWritten& p) { Event e = make(EventType::HomeSetpointWritten, t); e.setpoint = p; return e; }
  static Event of(std::uint64_t t, const HomeModeWritten& p) { Event e = make(EventType::HomeModeWritten, t); e.mode = p; return e; }
  static Event of(std::uint64_t t, const BleConnected& p) { Event e = make(EventType::BleConnected, t); e.connected = p; return e; }
  static Event of(std::uint64_t t, const BleDisconnected& p) { Event e = make(EventType::BleDisconnected, t); e.disconnected = p; return e; }
  static Event of(std::uint64_t t, const BleSubscribed& p) { Event e = make(EventType::BleSubscribed, t); e.subscribed = p; return e; }
  static Event of(std::uint64_t t, const BatterySample& p) { Event e = make(EventType::BatterySample, t); e.battery = p; return e; }
  static Event of(std::uint64_t t, const ThreadState& p) { Event e = make(EventType::ThreadState, t); e.thread = p; return e; }
  static Event of(std::uint64_t t, const MatterState& p) { Event e = make(EventType::MatterState, t); e.matter = p; return e; }
  static Event of(std::uint64_t t, const Boot& p) { Event e = make(EventType::Boot, t); e.boot = p; return e; }
  static Event of(std::uint64_t t, const ButtonEdge& p) { Event e = make(EventType::ButtonEdge, t); e.button = p; return e; }
  static Event of(std::uint64_t t, const GripEdge& p) { Event e = make(EventType::GripEdge, t); e.grip = p; return e; }

 private:
  static Event make(EventType type, std::uint64_t t) {
    Event e{};
    e.type = type;
    e.ticks = t;
    return e;
  }
};

// ---------------------------------------------------------------------------------------------
// Commands (core -> adapters).

enum class LedPattern : std::uint8_t { Off, BootFlash, BatteryWarning };

// CPS packet without crank data (CpsPolicy::ZeroWatts): flags u16 + power s16.
constexpr std::size_t kCpsPowerOnlySize = 4;

struct NotifyCsc {
  std::array<std::uint8_t, kCscMeasurementSize> bytes;  // to every CSC subscriber
};
struct NotifyCps {
  std::array<std::uint8_t, kCpsMeasurementSize> bytes;  // to every CPS subscriber
  std::uint8_t len;  // kCpsMeasurementSize, or kCpsPowerOnlySize (no crank data)
};
struct SetBatteryLevel {
  std::uint8_t percent;
};
// The power state behind the Battery Service's Battery Level Status (BAS 1.1, Apple ADG ch. 33).
// Sent once at boot right after SetBatteryLevel, then only when one of these fields changes and
// never for a percent change alone: ADG 33.1 wants a level change notified on Battery Level and a
// power-state change on Battery Level Status, each on its own characteristic.
struct SetBatteryStatus {
  bool external_power;  // USB (VBUS) present, or the charger reports charging
  bool charging;        // the charger's status pin
  BatteryState state;   // Battery::state(): always OK while on external power
};
struct AdvStart {
  std::uint16_t interval_units;  // 0.625 ms
};
struct AdvStop {};
struct DisconnectAll {};
struct ReportHomeSetpoint {
  std::int16_t centi_degrees;  // our write-back: arrives again as HomeSetpointWritten{Device}
};
struct ReportHomeMode {
  std::uint8_t mode;
};
struct ReportHomeLocalTemperature {
  std::int16_t centi_degrees;  // = level * 100 (architecture appendix A.2)
};
struct StartMatter {};    // boot only, never in ble_only, safe mode or low battery
struct SampleBattery {};  // measure now (radio quiet) and reply with BatterySample
struct PersistLevel {
  std::uint8_t level;  // 0 = erase the stored level
};
struct PersistCrashLoop {
  std::uint32_t uptimes[CrashLoop::kResets];
  std::uint8_t count;
};
struct JournalPersist {
  JournalRecord record;
};
struct Led {
  LedPattern pattern;
};
struct EnterLowBattery {};  // radio off, System OFF
struct ArmTick {
  bool on;  // 1 Hz Tick events on/off
};
struct ArmTimer {
  std::uint64_t delay_ticks;  // one Tick{Deadline} after this delay (replaces the previous); kNoDeadline = cancel
};
// The picture in AppCore::framebuffer() changed: copy it before the next handle() and show it.
// No pixels in the command (1 kB each would make the queue 32 kB). Never sent while the display
// was last told Off.
struct DisplayFrame {};
struct DisplayPower {
  UiBrightness level;  // Off = panel asleep; Dim / Full = on at that contrast
};
// Restart into the UF2 bootloader (both buttons held 10 s). Comes after DisplayPower{Off}.
struct EnterBootloader {};
// The grip board (FW3.14): on = E (D7) high and the pull-up on D6, while ACTIVE; off otherwise. Sent when the
// wanted state differs from the last one sent (a command that met a full queue is sent again with the next event).
struct GripPower {
  bool on;
};

enum class CommandType : std::uint8_t {
  NotifyCsc,
  NotifyCps,
  SetBatteryLevel,
  AdvStart,
  AdvStop,
  DisconnectAll,
  ReportHomeSetpoint,
  ReportHomeMode,
  ReportHomeLocalTemperature,
  StartMatter,
  SampleBattery,
  PersistLevel,
  PersistCrashLoop,
  JournalPersist,
  Led,
  EnterLowBattery,
  ArmTick,
  ArmTimer,
  DisplayFrame,
  DisplayPower,
  EnterBootloader,
  SetBatteryStatus,  // appended (R7): the values above stay as they were
  GripPower,         // appended (FW3.14)
};

struct Command {
  CommandType type;
  union {
    NotifyCsc csc;
    NotifyCps cps;
    SetBatteryLevel battery_level;
    AdvStart adv_start;
    AdvStop adv_stop;
    DisconnectAll disconnect_all;
    ReportHomeSetpoint home_setpoint;
    ReportHomeMode home_mode;
    ReportHomeLocalTemperature home_local_temperature;
    StartMatter start_matter;
    SampleBattery sample_battery;
    PersistLevel persist_level;
    PersistCrashLoop persist_crash_loop;
    JournalPersist journal_persist;
    Led led;
    EnterLowBattery enter_low_battery;
    ArmTick arm_tick;
    ArmTimer arm_timer;
    DisplayFrame display_frame;
    DisplayPower display_power;
    EnterBootloader enter_bootloader;
    SetBatteryStatus battery_status;
    GripPower grip_power;
  };

  static Command of(const NotifyCsc& p) { Command c = make(CommandType::NotifyCsc); c.csc = p; return c; }
  static Command of(const NotifyCps& p) { Command c = make(CommandType::NotifyCps); c.cps = p; return c; }
  static Command of(const SetBatteryLevel& p) { Command c = make(CommandType::SetBatteryLevel); c.battery_level = p; return c; }
  static Command of(const AdvStart& p) { Command c = make(CommandType::AdvStart); c.adv_start = p; return c; }
  static Command of(const AdvStop& p) { Command c = make(CommandType::AdvStop); c.adv_stop = p; return c; }
  static Command of(const DisconnectAll& p) { Command c = make(CommandType::DisconnectAll); c.disconnect_all = p; return c; }
  static Command of(const ReportHomeSetpoint& p) { Command c = make(CommandType::ReportHomeSetpoint); c.home_setpoint = p; return c; }
  static Command of(const ReportHomeMode& p) { Command c = make(CommandType::ReportHomeMode); c.home_mode = p; return c; }
  static Command of(const ReportHomeLocalTemperature& p) { Command c = make(CommandType::ReportHomeLocalTemperature); c.home_local_temperature = p; return c; }
  static Command of(const StartMatter& p) { Command c = make(CommandType::StartMatter); c.start_matter = p; return c; }
  static Command of(const SampleBattery& p) { Command c = make(CommandType::SampleBattery); c.sample_battery = p; return c; }
  static Command of(const PersistLevel& p) { Command c = make(CommandType::PersistLevel); c.persist_level = p; return c; }
  static Command of(const PersistCrashLoop& p) { Command c = make(CommandType::PersistCrashLoop); c.persist_crash_loop = p; return c; }
  static Command of(const JournalPersist& p) { Command c = make(CommandType::JournalPersist); c.journal_persist = p; return c; }
  static Command of(const Led& p) { Command c = make(CommandType::Led); c.led = p; return c; }
  static Command of(const EnterLowBattery& p) { Command c = make(CommandType::EnterLowBattery); c.enter_low_battery = p; return c; }
  static Command of(const ArmTick& p) { Command c = make(CommandType::ArmTick); c.arm_tick = p; return c; }
  static Command of(const ArmTimer& p) { Command c = make(CommandType::ArmTimer); c.arm_timer = p; return c; }
  static Command of(const DisplayFrame& p) { Command c = make(CommandType::DisplayFrame); c.display_frame = p; return c; }
  static Command of(const DisplayPower& p) { Command c = make(CommandType::DisplayPower); c.display_power = p; return c; }
  static Command of(const EnterBootloader& p) { Command c = make(CommandType::EnterBootloader); c.enter_bootloader = p; return c; }
  static Command of(const SetBatteryStatus& p) { Command c = make(CommandType::SetBatteryStatus); c.battery_status = p; return c; }
  static Command of(const GripPower& p) { Command c = make(CommandType::GripPower); c.grip_power = p; return c; }

 private:
  static Command make(CommandType type) {
    Command c{};
    c.type = type;
    return c;
  }
};

// Fixed-capacity command sink. A push beyond capacity is dropped and counted; the caller drains
// (clear()) after executing the commands of one handle() call.
class CommandQueue {
 public:
  static constexpr std::size_t kMaxCapacity = 32;

  explicit CommandQueue(std::size_t capacity = kMaxCapacity)
      : capacity_(capacity > kMaxCapacity ? kMaxCapacity : capacity) {}

  bool push(const Command& c) {
    if (size_ >= capacity_) {
      if (overflows_ != UINT32_MAX) ++overflows_;
      return false;
    }
    items_[size_++] = c;
    return true;
  }
  void clear() { size_ = 0; }
  std::size_t size() const { return size_; }
  std::size_t capacity() const { return capacity_; }
  const Command& operator[](std::size_t i) const { return items_[i]; }
  std::uint32_t overflows() const { return overflows_; }  // cumulative, never reset by clear()

 private:
  Command items_[kMaxCapacity] = {};
  std::size_t capacity_;
  std::size_t size_ = 0;
  std::uint32_t overflows_ = 0;
};

}  // namespace xbike
