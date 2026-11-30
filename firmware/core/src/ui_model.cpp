#include "xbike/ui_model.h"

#include <algorithm>
#include <initializer_list>
#include <tuple>

namespace xbike {
namespace {

// Burn-in protection: one step per `shift_ticks`, cycling inside a 2 x 2 pixel square.
constexpr std::size_t kShiftSteps = 4;
constexpr std::uint8_t kShiftX[kShiftSteps] = {0, 1, 1, 0};
constexpr std::uint8_t kShiftY[kShiftSteps] = {0, 0, 1, 1};

// The ranges UiView documents.
constexpr std::uint8_t kMaxBatteryPercent = 100;
constexpr std::uint16_t kMaxCadenceRpm = 250;

bool battery_low(BatteryState state) { return state != BatteryState::OK; }

// The status is untrusted: out-of-range values are brought into the ranges of UiView. An unknown
// battery state counts as low (battery_low), an unknown trust state as not CONFLICT.
UiStatus sanitized(UiStatus s) {
  if (s.level > kMaxLevel) s.level = 0;  // no level, rather than a wrong one
  s.battery_percent = std::min(s.battery_percent, kMaxBatteryPercent);
  s.cadence_rpm = std::min(s.cadence_rpm, kMaxCadenceRpm);
  return s;
}

auto fields(const UiView& v) {
  return std::tie(v.screen, v.brightness, v.level, v.cadence_rpm, v.power_w, v.power_valid,
                  v.safe_mode, v.battery_percent, v.charging, v.ble_connected, v.shift_x,
                  v.shift_y, v.fw_version, v.battery_mv, v.reset_reason, v.address_tail,
                  v.bootloader_countdown_s, v.boot_step, v.connected_step, v.celebrate_step);
}

// Nothing is drawn while the display stays off. The celebration's picture depends on its step alone: between its
// steps nothing redraws it (a new cadence, the burn-in offset or the brightness wait for the next step).
bool redraw_needed(const UiView& before, const UiView& after) {
  if (before.screen == UiScreen::Off && after.screen == UiScreen::Off) return false;
  if (before.screen == UiScreen::Celebrate && after.screen == UiScreen::Celebrate) {
    return before.celebrate_step != after.celebrate_step;
  }
  return fields(before) != fields(after);
}

// The screens that carry the status marks, and so the "connected" confirmation.
bool shows_status(UiScreen s) {
  return s == UiScreen::Ride || s == UiScreen::LevelPrompt || s == UiScreen::CheckLevel;
}

// Frame `step` (0-based) of an animation that started at `start`, frames `period` apart, `steps` frames in all.
std::uint8_t motion_step(std::uint64_t start, std::uint64_t period, std::uint8_t steps, std::uint64_t at) {
  return static_cast<std::uint8_t>(std::min<std::uint64_t>((at - start) / period, steps - 1u));
}

// When the frame after the one shown at `at` starts, or kNoDeadline after the last frame.
std::uint64_t next_step_at(std::uint64_t start, std::uint64_t period, std::uint8_t steps, std::uint64_t at) {
  const std::uint64_t next = (at - start) / period + 1;
  if (next >= steps || period > kNoDeadline / next) return kNoDeadline;
  return add_sat(start, next * period);
}

}  // namespace

UiModel::UiModel(const UiConfig& config) : cfg_(config) {
  cfg_.shift_ticks = std::max<std::uint64_t>(cfg_.shift_ticks, 1);
  // A step is at least one tick (its deadlines never repeat) and at most the whole animation.
  cfg_.boot_step_ticks = std::clamp<std::uint64_t>(cfg_.boot_step_ticks, 1, std::max<std::uint64_t>(cfg_.boot_ticks, 1));
  cfg_.connected_step_ticks =
      std::clamp<std::uint64_t>(cfg_.connected_step_ticks, 1, std::max<std::uint64_t>(cfg_.connected_ticks, 1));
  cfg_.celebrate_step_ticks =
      std::clamp<std::uint64_t>(cfg_.celebrate_step_ticks, 1, std::max<std::uint64_t>(cfg_.celebrate_ticks, 1));
}

// --- Inputs -------------------------------------------------------------------------------------
// Every input: advance() to its time (timers walked, the visible message paused), change the
// state, then finish() (the visible message resumed, the view composed and compared).

UiResult UiModel::on_button(const ButtonEvent& event) {
  const UiView before = view_;
  const std::uint64_t t = advance(event.at);
  celebrate_until_ = 0;  // any button event ends the celebration, then acts as usual
  UiResult result;
  switch (event.kind) {
    case ButtonEventKind::Press:
      result = on_press(event.id, t);
      break;
    case ButtonEventKind::Repeat:
      // DECISION: a repeat never acts on a message. One that appeared mid-hold was not there when
      // the hold began, so the rest of the hold is consumed; it only keeps the display awake (U36).
      if (hold_consumed_ || top() != kMessageCount) {
        hold_consumed_ = true;
        touch(t);
      } else {
        result = on_press(event.id, t);
      }
      break;
    case ButtonEventKind::BothHeld2s:
      touch(t);
      raise(kInfo);
      chord_held_ = true;
      bootloader_at_ = add_sat(t, cfg_.info_to_bootloader_ticks);
      break;
    case ButtonEventKind::BothHeld10s:
      // The display goes dark in this same step (D14); the app then resets into the bootloader.
      on_ = false;
      chord_held_ = false;
      slots_[kInfo] = Slot{};
      result.command = UiCommand::EnterBootloader;
      break;
    case ButtonEventKind::BothReleased:
      touch(t);
      chord_held_ = false;  // INFO stays for its 10 s (U11)
      break;
  }
  return finish(before, result);
}

UiResult UiModel::on_activity(ActivityEvent event, std::uint64_t ticks) {
  const UiView before = view_;
  const std::uint64_t t = advance(ticks);
  if (event == ActivityEvent::BecameActive) {
    // DECISION: a ride start counts as a pulse (it is made of pulses), so the prompt is seen
    // whichever of the two the app reports first.
    if (cfg_.on_while_riding) keep_on(t, cfg_.off_ticks);
    raise(kLevelPrompt);
  } else if (event == ActivityEvent::BecameIdle) {
    slots_[kLevelPrompt] = Slot{};  // DECISION: a LEVEL? not answered by the end of the ride lapses
  }
  return finish(before, UiResult{});
}

UiResult UiModel::on_pulse(std::uint64_t ticks) {
  const UiView before = view_;
  const std::uint64_t t = advance(ticks);
  if (cfg_.on_while_riding) keep_on(t, cfg_.off_ticks);
  return finish(before, UiResult{});
}

UiResult UiModel::on_boot(std::uint64_t ticks) {
  const UiView before = view_;
  const std::uint64_t t = advance(ticks);
  if (!on_) {
    boot_at_ = t;
    boot_until_ = add_sat(t, cfg_.boot_ticks);
  }
  return finish(before, UiResult{});
}

UiResult UiModel::on_celebrate(std::uint64_t ticks) {
  const UiView before = view_;
  const std::uint64_t t = advance(ticks);
  if (on_ && top() == kMessageCount) {  // skipped, not queued; never wakes the display or keeps it on
    celebrate_at_ = t;
    celebrate_until_ = add_sat(t, cfg_.celebrate_ticks);
  }
  UiResult r = finish(before, UiResult{});
  r.celebration_started = view_.screen == UiScreen::Celebrate;  // not with a zero length
  return r;
}

UiResult UiModel::set_status(const UiStatus& raw, std::uint64_t ticks) {
  const UiView before = view_;
  const std::uint64_t t = advance(ticks);
  const UiStatus status = sanitized(raw);
  if (!status.ble_subscribed) {
    connected_until_ = 0;
  } else if (!status_.ble_subscribed && on_) {
    connected_at_ = t;
    connected_until_ = add_sat(t, cfg_.connected_ticks);
  }
  // DECISION: "LOW BATTERY below 3.50 V" means any state other than OK (WARNING and below).
  // Raised while the display is off it waits; the wake raises it afresh anyway.
  if (!battery_low(status.battery)) {
    slots_[kLowBattery] = Slot{};
  } else if (!battery_low(status_.battery)) {
    raise(kLowBattery);
  }
  const bool conflict = status.trust == TrustState::CONFLICT;
  if (!conflict) {
    slots_[kCheckLevel] = Slot{};
  } else if (status_.trust != TrustState::CONFLICT) {
    raise(kCheckLevel);  // on the edge only: once confirmed it stays closed until a new CONFLICT
  }
  status_ = status;
  level_ = status.level;  // the app's level always wins over the mirror
  return finish(before, UiResult{});
}

UiResult UiModel::poll(std::uint64_t now_ticks) {
  const UiView before = view_;
  advance(now_ticks);
  return finish(before, UiResult{});
}

std::uint64_t UiModel::ticks_until_deadline(std::uint64_t now_ticks) const {
  std::uint64_t due = std::min({next_transition(), countdown_due(now_), motion_due(now_)});
  if (brightness(now_) == UiBrightness::Full) due = std::min(due, full_until_);  // Full -> Dim
  if (due == kNoDeadline) return kNoDeadline;
  return due > now_ticks ? due - now_ticks : 0;
}

// --- Time ---------------------------------------------------------------------------------------

// Walks every timed transition up to `ticks` in order, so a late call ends where an on-time one
// would. A timestamp older than the newest one seen is taken as the newest. Ends with the visible
// message paused, so the caller can change any state; finish() resumes it.
std::uint64_t UiModel::advance(std::uint64_t ticks) {
  const std::uint64_t to = std::max(ticks, now_);
  for (std::uint64_t at = next_transition(); at != kNoDeadline && at <= to;
       at = next_transition()) {
    transition(at);
  }
  pause(to);
  now_ = to;
  return to;
}

std::uint64_t UiModel::next_transition() const {
  const std::uint64_t display = on_ ? std::min(on_until_, next_shift_at_) : kNoDeadline;
  return std::min(display, visible_until());
}

// Everything due at `at`; each part moves its own deadline past `at`.
void UiModel::transition(std::uint64_t at) {
  pause(at);
  for (Slot& slot : slots_) {
    if (slot.due && slot.left == 0) slot = Slot{};
  }
  if (on_ && on_until_ <= at) on_ = false;
  if (on_ && next_shift_at_ <= at) {
    shift_index_ = (shift_index_ + 1) % kShiftSteps;
    next_shift_at_ = add_sat(next_shift_at_, cfg_.shift_ticks);
  }
  resume(at);
}

// --- Display power ------------------------------------------------------------------------------

bool UiModel::touch(std::uint64_t at) {
  full_until_ = add_sat(at, cfg_.full_ticks);
  return keep_on(at, cfg_.on_while_riding ? cfg_.off_ticks : cfg_.full_ticks);
}

// `keep` is the same for every caller in a configuration and time never goes back, so the new
// deadline is never earlier than the old one.
bool UiModel::keep_on(std::uint64_t at, std::uint64_t keep) {
  const bool was_on = on_;
  on_until_ = add_sat(at, keep);
  if (!was_on) wake(at);
  return was_on;
}

void UiModel::wake(std::uint64_t at) {
  on_ = true;
  boot_until_ = 0;       // a wake ends the boot mark
  connected_until_ = 0;  // and never continues a confirmation from an earlier wake
  celebrate_until_ = 0;  // nor a celebration
  // DECISION: the offset carries on where it stopped, so short wakes do not all wear offset 0.
  next_shift_at_ = add_sat(at, cfg_.shift_ticks);
  if (battery_low(status_.battery)) raise(kLowBattery);
}

UiBrightness UiModel::brightness(std::uint64_t at) const {
  if (!on_) return booting(at) ? UiBrightness::Dim : UiBrightness::Off;
  return at < full_until_ ? UiBrightness::Full : UiBrightness::Dim;
}

// --- Messages -----------------------------------------------------------------------------------

void UiModel::raise(std::size_t message) {
  const std::uint64_t durations[kMessageCount] = {cfg_.info_ticks, cfg_.low_battery_ticks,
                                                  kNoDeadline, cfg_.prompt_ticks};
  slots_[message] = Slot{true, durations[message]};
}

std::size_t UiModel::top() const {
  for (std::size_t m = 0; m < kMessageCount; ++m) {
    if (slots_[m].due) return m;
  }
  return kMessageCount;
}

// Stops the visible message's timer, keeping the time it still owes.
void UiModel::pause(std::uint64_t at) {
  if (visible_ == kMessageCount) return;
  Slot& slot = slots_[visible_];
  if (slot.left != kNoDeadline) slot.left -= std::min(slot.left, at - visible_since_);
  visible_ = kMessageCount;
}

// Starts the timer of whichever message is visible now.
void UiModel::resume(std::uint64_t at) {
  visible_ = on_ ? top() : kMessageCount;
  visible_since_ = at;
}

std::uint64_t UiModel::visible_until() const {
  if (visible_ == kMessageCount || slots_[visible_].left == kNoDeadline) return kNoDeadline;
  return add_sat(visible_since_, slots_[visible_].left);
}

// --- Presses ------------------------------------------------------------------------------------

UiResult UiModel::on_press(ButtonId id, std::uint64_t at) {
  hold_consumed_ = true;      // unless it turns out to be a level step
  // DECISION (R5, to confirm with the owner): during the boot mark the display is lit but not "on", so a press
  // then is a wake like any press on a dark display and does not change the level (U7). Pinned by tests.
  if (!touch(at)) return {};  // the display was off: this press only wakes it (U7, U8)
  const std::size_t m = top();
  if (m != kMessageCount) {
    // DECISION: a press on any message only closes it. On LEVEL? and CHECK LEVEL it also confirms
    // the level (decided 2026-11-29); on INFO and LOW BATTERY it does nothing else (U23).
    slots_[m] = Slot{};
    return m == kCheckLevel || m == kLevelPrompt ? confirm_level() : UiResult{};
  }
  hold_consumed_ = false;
  return propose_level(level_ == 0 ? kMinLevel : level_ + (id == ButtonId::Up ? 1 : -1));
}

UiResult UiModel::confirm_level() {
  // DECISION: with no level stored there is nothing to confirm; the press selects level 1 (U17).
  if (level_ == 0) return propose_level(kMinLevel);
  UiResult result;
  result.command = UiCommand::ConfirmLevel;
  return result;
}

UiResult UiModel::propose_level(int wanted) {
  UiResult result;
  // DECISION: a press at the limit proposes nothing but still asks for a redraw (U4: "the press
  // is visibly taken").
  result.view_changed = true;
  const auto next = static_cast<std::uint8_t>(std::clamp<int>(wanted, kMinLevel, kMaxLevel));
  if (next == level_) return result;
  level_ = next;
  result.command = UiCommand::SetLevel;
  result.level = next;
  return result;
}

// --- Output -------------------------------------------------------------------------------------

UiResult UiModel::finish(const UiView& before, UiResult result) {
  resume(now_);
  compose(now_);
  result.view_changed = result.view_changed || redraw_needed(before, view_);
  result.brightness_changed = before.brightness != view_.brightness;
  return result;
}

void UiModel::compose(std::uint64_t at) {
  constexpr UiScreen kMessageScreen[kMessageCount] = {UiScreen::Info, UiScreen::LowBattery,
                                                      UiScreen::CheckLevel, UiScreen::LevelPrompt};
  const std::size_t m = top();
  if (m != kMessageCount) celebrate_until_ = 0;  // a message on top ends the celebration for good
  if (!on_) {
    view_.screen = booting(at) ? UiScreen::Boot : UiScreen::Off;
  } else if (m != kMessageCount) {
    view_.screen = kMessageScreen[m];
  } else {
    view_.screen = celebrating(at) ? UiScreen::Celebrate : UiScreen::Ride;
  }
  view_.brightness = brightness(at);
  view_.level = level_;
  view_.cadence_rpm = status_.cadence_rpm;
  view_.power_w = status_.power_w;
  view_.power_valid = status_.power_valid;
  view_.safe_mode = status_.safe_mode;
  view_.battery_percent = status_.battery_percent;
  view_.charging = status_.charging;
  view_.ble_connected = status_.ble_connected;
  view_.shift_x = kShiftX[shift_index_];
  view_.shift_y = kShiftY[shift_index_];
  view_.fw_version = status_.fw_version;
  view_.battery_mv = status_.battery_mv;
  view_.reset_reason = status_.reset_reason;
  view_.address_tail = status_.address_tail;
  view_.bootloader_countdown_s = view_.screen == UiScreen::Info ? countdown_s(at) : 0;
  view_.boot_step =
      view_.screen == UiScreen::Boot ? motion_step(boot_at_, cfg_.boot_step_ticks, kBootSteps, at) : std::uint8_t{0};
  view_.connected_step =
      shows_status(view_.screen) && confirming(at)
          ? static_cast<std::uint8_t>(1 + motion_step(connected_at_, cfg_.connected_step_ticks, kConnectedSteps, at))
          : std::uint8_t{0};
  view_.celebrate_step = view_.screen == UiScreen::Celebrate
                             ? motion_step(celebrate_at_, cfg_.celebrate_step_ticks, kCelebrateSteps, at)
                             : std::uint8_t{0};
}

// The next tick at which the boot mark, the confirmation or the celebration shows its next frame or ends.
std::uint64_t UiModel::motion_due(std::uint64_t at) const {
  std::uint64_t due = kNoDeadline;
  if (booting(at)) {
    due = std::min(next_step_at(boot_at_, cfg_.boot_step_ticks, kBootSteps, at), boot_until_);
  }
  if (shows_status(view_.screen) && confirming(at)) {
    due = std::min({due, next_step_at(connected_at_, cfg_.connected_step_ticks, kConnectedSteps, at),
                    connected_until_});
  }
  if (view_.screen == UiScreen::Celebrate && celebrating(at)) {
    due = std::min({due, next_step_at(celebrate_at_, cfg_.celebrate_step_ticks, kCelebrateSteps, at),
                    celebrate_until_});
  }
  return due;
}

// Whole seconds left before BothHeld10s, rounded up, during the last `countdown_ticks`; else 0.
std::uint8_t UiModel::countdown_s(std::uint64_t at) const {
  if (!chord_held_ || at >= bootloader_at_) return 0;
  const std::uint64_t left = bootloader_at_ - at;
  if (left > cfg_.countdown_ticks) return 0;
  return static_cast<std::uint8_t>((left + kTicksPerSecond - 1) / kTicksPerSecond);
}

// The next tick at which countdown_s() changes.
std::uint64_t UiModel::countdown_due(std::uint64_t at) const {
  if (!chord_held_ || at >= bootloader_at_) return kNoDeadline;
  const std::uint8_t shown = countdown_s(at);
  if (shown == 0) return bootloader_at_ - cfg_.countdown_ticks;  // > at: left > countdown_ticks
  return bootloader_at_ - static_cast<std::uint64_t>(shown - 1) * kTicksPerSecond;
}

}  // namespace xbike
