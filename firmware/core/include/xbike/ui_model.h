#pragma once
// UI model (architecture 3.4.1, plan section 5): what the display shows, with no pixels.
//
// Inputs: button events (button.h), activity edges, accepted reed pulses, the device status and
// time. Output: the current UiView, plus per call an edge-triggered UiResult that says whether the
// picture or the panel brightness changed and which command, if any, the app must carry out.
//
// The level: the app (level_trust) is the source of truth. This model mirrors the level it is told
// through set_status() and proposes edits (SetLevel). It updates its mirror at once when it
// proposes, so repeats compose before the app echoes the level back.
// The app's side of the contract: after handling every UiResult command (accepted, rejected or
// dropped) and at least once per Tick it calls set_status() with the level actually in use. The
// next set_status() always wins over the mirror, so a rejected SetLevel heals there.
// set_status() takes the status as untrusted: a level above 16 counts as none, the battery percent
// is cut to 100 and the cadence to 250 (the ranges of UiView).
//
// The display is on while a press or a pulse keeps it alive (Full for 30 s after a press, then
// Dim; Off 60 s after the last press and the last accepted pulse). On top of the ride screen come
// messages, highest first: INFO (user-requested), LOW BATTERY, CHECK LEVEL, LEVEL?. One is shown at
// a time. DECISION: a timed message's timer runs only while it is visible (on top, display on);
// covered, it pauses and later resumes with the time left, so messages due together are shown one
// after another, each for its full time. INFO is never covered: its 10 s run from BothHeld2s.
// DECISION: messages never switch the display on; they wait for the next wake.
//
// Motion (R5): two short animations, each a handful of real frames, both pure functions of time (no state
// changes at their steps, so they never delay a press or a pulse and never run while idle):
// - the boot mark: after on_boot() the display shows the product name, dimmed, for `boot_ticks`, then goes dark.
//   DECISION: it is not a wake: a press during it only wakes the display (U7), a pulse wakes it as always, and
//   either ends it at once.
// - the "connected" confirmation: when a Watch subscribes (UiStatus::ble_subscribed rises) while the display is
//   on, the status marks give way to a check and "CONNECTED" for `connected_ticks`. DECISION: a subscription
//   while the display is off shows nothing (the connection mark says it at the next wake); the confirmation
//   ends early when the Watch unsubscribes or the display goes off, and is drawn on the screens with the status
//   marks only (ride, LEVEL?, CHECK LEVEL).
// - the celebration (FW3.14): on_celebrate() (hands on the grips, at most once per 10 minutes: grip_touch.h)
//   replaces the ride screen for `celebrate_ticks` with two raised hands, in kCelebrateSteps frames
//   `celebrate_step_ticks` apart. DECISION: it is shown only while the display is on and the ride screen is on top;
//   with a message on top or the display off it is skipped, not queued, and UiResult::celebration_started tells the
//   caller so (the cooldown starts only for one shown). It neither wakes the display nor keeps it
//   on. A button event ends it at once and then acts as usual (a press steps the level, as on the ride screen); a
//   message raised meanwhile, or the display going off, ends it too. Between its steps nothing redraws it (a new
//   cadence, the burn-in offset or the brightness wait for the next step), so it costs one frame per step and one
//   to return.
// All deadlines saturate at the end of time (add_sat): what would fall due after it never does.
#include <array>
#include <cstddef>
#include <cstdint>

#include "xbike/activity.h"     // ActivityEvent
#include "xbike/battery.h"      // BatteryState
#include "xbike/button.h"       // ButtonEvent
#include "xbike/level_trust.h"  // TrustState, kMinLevel, kMaxLevel
#include "xbike/ticks.h"
#include "xbike/ui_view.h"

namespace xbike {

struct UiConfig {
  std::uint64_t full_ticks = 30ULL * kTicksPerSecond;  // Full brightness after the last press
  std::uint64_t off_ticks = 60ULL * kTicksPerSecond;   // Off after the last press and the last pulse
  // Open question Q10. true (default): pedalling keeps the display on, dimmed. false: the
  // alternative, the display is off `full_ticks` after the last press and pedalling neither wakes
  // it nor keeps it on (a LEVEL? prompt then waits for the next press to be seen).
  bool on_while_riding = true;
  std::uint64_t prompt_ticks = 15ULL * kTicksPerSecond;      // LEVEL? at ride start
  std::uint64_t low_battery_ticks = 5ULL * kTicksPerSecond;  // LOW BATTERY
  std::uint64_t info_ticks = 10ULL * kTicksPerSecond;        // INFO, from BothHeld2s
  // INFO counts down the last `countdown_ticks` before BothHeld10s, which comes this long after
  // BothHeld2s.
  std::uint64_t info_to_bootloader_ticks = kBothBootloaderHoldTicks - kBothInfoHoldTicks;
  std::uint64_t countdown_ticks = 5ULL * kTicksPerSecond;
  std::uint64_t shift_ticks = 60ULL * kTicksPerSecond;  // burn-in pixel shift while on
  // Motion (R5, proposed): the boot mark shows the product name, dimmed, for `boot_ticks` after power-on, wiped
  // in over kBootSteps frames `boot_step_ticks` apart; the "connected" confirmation replaces the status marks for
  // `connected_ticks` after a Watch subscribes, in kConnectedSteps frames `connected_step_ticks` apart.
  std::uint64_t boot_ticks = kTicksPerSecond * 3 / 2;
  std::uint64_t boot_step_ticks = kTicksPerSecond * 2 / 25;  // 80 ms
  std::uint64_t connected_ticks = 2ULL * kTicksPerSecond;
  std::uint64_t connected_step_ticks = kTicksPerSecond * 3 / 25;  // 120 ms
  std::uint64_t celebrate_ticks = 2ULL * kTicksPerSecond;   // the celebration: kCelebrateSteps frames
  std::uint64_t celebrate_step_ticks = kTicksPerSecond / 4;  // 250 ms
};

// Everything the app knows that the screen shows or the rules depend on.
struct UiStatus {
  std::uint8_t level = 0;  // the level in use (level_trust), 1..16; 0 = none stored
  TrustState trust = TrustState::NO_LEVEL;
  BatteryState battery = BatteryState::OK;
  std::uint8_t battery_percent = 0;
  bool charging = false;
  bool ble_connected = false;
  bool ble_subscribed = false;  // a central (the Watch) is subscribed to cadence or power
  std::uint16_t cadence_rpm = 0;
  std::uint16_t power_w = 0;
  bool power_valid = false;
  bool safe_mode = false;
  // Information screen.
  std::array<char, 16> fw_version{};
  std::uint16_t battery_mv = 0;
  std::uint8_t reset_reason = 0;
  std::uint16_t address_tail = 0;
};

enum class UiCommand : std::uint8_t {
  None,
  SetLevel,         // the rider chose `UiResult::level`: a rider decision for level_trust
  ConfirmLevel,     // a press closed LEVEL? or CHECK LEVEL: the rider confirms the level in use
  EnterBootloader,  // both held 10 s: the display is already off in this view
};

// Edge-triggered result of one call.
struct UiResult {
  bool view_changed = false;        // redraw: the picture differs (never while staying Off)
  bool brightness_changed = false;  // switch the panel: Off / Dim / Full differs
  UiCommand command = UiCommand::None;
  std::uint8_t level = 0;  // SetLevel only
  bool celebration_started = false;  // on_celebrate only: the celebration is now shown (else it was skipped)
};

class UiModel {
 public:
  // The shift period is at least one tick, so no configuration can make a poll loop forever.
  explicit UiModel(const UiConfig& config = UiConfig());

  UiResult on_button(const ButtonEvent& event);  // time is event.at
  UiResult on_activity(ActivityEvent event, std::uint64_t ticks);
  UiResult on_pulse(std::uint64_t ticks);  // an accepted reed pulse
  UiResult on_boot(std::uint64_t ticks);   // power-on: the boot mark, unless the display is already on
  // A celebration is due: shown on the ride screen (celebration_started), else dropped.
  UiResult on_celebrate(std::uint64_t ticks);
  UiResult set_status(const UiStatus& raw, std::uint64_t ticks);
  UiResult poll(std::uint64_t now_ticks);

  // Ticks from `now_ticks` until poll() could change the view (0 if already due), or kNoDeadline.
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

  const UiView& view() const { return view_; }

 private:
  // Messages in priority order, highest first.
  // NOLINTNEXTLINE(performance-enum-size): an array index; a private constant, not stored.
  enum Message : std::size_t { kInfo, kLowBattery, kCheckLevel, kLevelPrompt, kMessageCount };

  struct Slot {
    bool due = false;       // raised and not yet closed
    std::uint64_t left = 0;  // visible time still owed; kNoDeadline = until a press or a status
  };

  std::uint64_t advance(std::uint64_t ticks);
  void transition(std::uint64_t at);
  std::uint64_t next_transition() const;
  UiResult finish(const UiView& before, UiResult result);
  void pause(std::uint64_t at);
  void resume(std::uint64_t at);
  std::uint64_t visible_until() const;
  void compose(std::uint64_t at);
  std::size_t top() const;
  UiBrightness brightness(std::uint64_t at) const;

  bool touch(std::uint64_t at);  // a button event: returns whether the display was already on
  bool keep_on(std::uint64_t at, std::uint64_t keep);
  void wake(std::uint64_t at);
  void raise(std::size_t message);
  UiResult on_press(ButtonId id, std::uint64_t at);
  UiResult propose_level(int wanted);
  UiResult confirm_level();
  std::uint8_t countdown_s(std::uint64_t at) const;
  std::uint64_t countdown_due(std::uint64_t at) const;
  bool booting(std::uint64_t at) const { return !on_ && at < boot_until_; }
  bool confirming(std::uint64_t at) const { return on_ && at < connected_until_; }
  bool celebrating(std::uint64_t at) const { return on_ && at < celebrate_until_; }
  std::uint64_t motion_due(std::uint64_t at) const;

  UiConfig cfg_;
  UiView view_{};
  UiStatus status_{};
  std::uint8_t level_ = 0;  // mirror of the app's level, ahead of it right after a SetLevel
  std::uint64_t now_ = 0;

  bool on_ = false;
  std::uint64_t full_until_ = 0;
  std::uint64_t on_until_ = 0;
  std::uint64_t next_shift_at_ = 0;
  std::size_t shift_index_ = 0;

  std::array<Slot, kMessageCount> slots_{};
  std::size_t visible_ = kMessageCount;  // the message whose timer runs, if any
  std::uint64_t visible_since_ = 0;
  bool hold_consumed_ = false;  // the current hold woke, confirmed or dismissed: its repeats are ignored
  bool chord_held_ = false;     // between BothHeld2s and the end of the hold
  std::uint64_t bootloader_at_ = 0;

  // Motion: the boot mark (from boot_at_ until boot_until_, while the display is not on) and the "connected"
  // confirmation (from connected_at_ until connected_until_, while it is on). Each ends early when its
  // condition ends: a wake ends the boot mark, the display going off or the Watch unsubscribing the confirmation.
  std::uint64_t boot_at_ = 0;
  std::uint64_t boot_until_ = 0;
  std::uint64_t connected_at_ = 0;
  std::uint64_t connected_until_ = 0;
  // The celebration: from celebrate_at_ until celebrate_until_, while the display is on and no message is on top.
  std::uint64_t celebrate_at_ = 0;
  std::uint64_t celebrate_until_ = 0;
};

}  // namespace xbike
