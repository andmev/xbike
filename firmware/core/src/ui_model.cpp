#include "xbike/ui_model.h"

#include <algorithm>
#include <tuple>

namespace xbike {
namespace {

// Burn-in protection: one step per `shift_ticks`, cycling inside a 2 x 2 pixel square.
constexpr std::size_t kShiftSteps = 4;
constexpr std::uint8_t kShiftX[kShiftSteps] = {0, 1, 1, 0};
constexpr std::uint8_t kShiftY[kShiftSteps] = {0, 0, 1, 1};

bool battery_low(BatteryState state) { return state != BatteryState::OK; }

auto fields(const UiView& v) {
  return std::tie(v.screen, v.brightness, v.level, v.cadence_rpm, v.power_w, v.power_valid,
                  v.safe_mode, v.battery_percent, v.charging, v.ble_connected, v.shift_x,
                  v.shift_y, v.fw_version, v.battery_mv, v.reset_reason, v.address_tail,
                  v.bootloader_countdown_s);
}

// Nothing is drawn while the display stays off.
bool redraw_needed(const UiView& before, const UiView& after) {
  if (before.screen == UiScreen::Off && after.screen == UiScreen::Off) return false;
  return fields(before) != fields(after);
}

}  // namespace

// --- Inputs -------------------------------------------------------------------------------------

UiResult UiModel::on_button(const ButtonEvent& event) {
  const UiView before = view_;
  const std::uint64_t t = advance(event.at);
  UiResult result;
  switch (event.kind) {
    case ButtonEventKind::Press:
      result = on_press(event.id, t);
      break;
    case ButtonEventKind::Repeat:
      if (hold_consumed_) {
        touch(t);  // keeps the display awake (U36), changes nothing else
      } else {
        result = on_press(event.id, t);
      }
      break;
    case ButtonEventKind::BothHeld2s:
      touch(t);
      raise(kInfo);
      chord_held_ = true;
      bootloader_at_ = t + cfg_.info_to_bootloader_ticks;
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

UiResult UiModel::set_status(const UiStatus& status, std::uint64_t ticks) {
  const UiView before = view_;
  advance(ticks);
  // DECISION: "LOW BATTERY below 3.50 V" means any state other than OK (WARNING and below).
  // Reached while the display is off, it waits for the wake, which shows it anyway.
  if (!battery_low(status.battery)) {
    slots_[kLowBattery] = Slot{};
  } else if (!battery_low(status_.battery) && on_) {
    raise(kLowBattery);
  }
  const bool conflict = status.trust == TrustState::CONFLICT;
  if (!conflict) {
    slots_[kCheckLevel] = Slot{};
  } else if (status_.trust != TrustState::CONFLICT) {
    raise(kCheckLevel);  // on the edge only: once confirmed it stays closed until a new CONFLICT
  }
  status_ = status;
  level_ = status.level;
  return finish(before, UiResult{});
}

UiResult UiModel::poll(std::uint64_t now_ticks) {
  const UiView before = view_;
  advance(now_ticks);
  return finish(before, UiResult{});
}

std::uint64_t UiModel::ticks_until_deadline(std::uint64_t now_ticks) const {
  std::uint64_t due = std::min(next_transition(), countdown_due(now_));
  if (on_ && full_until_ > now_) due = std::min(due, full_until_);  // Full -> Dim
  if (due == kNoDeadline) return kNoDeadline;
  return due > now_ticks ? due - now_ticks : 0;
}

// --- Time ---------------------------------------------------------------------------------------

// Walks every timed transition up to `ticks` in order, so a late call ends where an on-time one
// would. A timestamp older than the newest one seen is taken as the newest.
std::uint64_t UiModel::advance(std::uint64_t ticks) {
  const std::uint64_t to = std::max(ticks, now_);
  for (std::uint64_t at = next_transition(); at != kNoDeadline && at <= to;
       at = next_transition()) {
    transition(at);
  }
  now_ = to;
  return to;
}

std::uint64_t UiModel::next_transition() const {
  std::uint64_t due = on_ ? std::min(on_until_, next_shift_at_) : kNoDeadline;
  for (const Slot& slot : slots_) {
    if (slot.shown) due = std::min(due, slot.until);
  }
  return due;
}

// Everything due at `at`; each part moves its own deadline past `at`.
void UiModel::transition(std::uint64_t at) {
  for (Slot& slot : slots_) {
    if (slot.shown && slot.until <= at) slot = Slot{};
  }
  if (on_ && on_until_ <= at) on_ = false;
  if (on_ && next_shift_at_ <= at) {
    shift_index_ = (shift_index_ + 1) % kShiftSteps;
    next_shift_at_ += cfg_.shift_ticks;
  }
  refresh(at);
}

// --- Display power ------------------------------------------------------------------------------

bool UiModel::touch(std::uint64_t at) {
  full_until_ = at + cfg_.full_ticks;
  return keep_on(at, cfg_.on_while_riding ? cfg_.off_ticks : cfg_.full_ticks);
}

bool UiModel::keep_on(std::uint64_t at, std::uint64_t keep) {
  const bool was_on = on_;
  on_until_ = was_on ? std::max(on_until_, at + keep) : at + keep;
  if (!was_on) wake(at);
  return was_on;
}

void UiModel::wake(std::uint64_t at) {
  on_ = true;
  // DECISION: the offset carries on where it stopped, so short wakes do not all wear offset 0.
  next_shift_at_ = at + cfg_.shift_ticks;
  if (battery_low(status_.battery)) raise(kLowBattery);
}

// --- Messages -----------------------------------------------------------------------------------

void UiModel::raise(std::size_t message) {
  slots_[message] = Slot{};
  slots_[message].due = true;
}

std::size_t UiModel::top() const {
  for (std::size_t m = 0; m < kMessageCount; ++m) {
    if (slots_[m].due) return m;
  }
  return kMessageCount;
}

// Starts the timer of the message that has just become visible.
void UiModel::refresh(std::uint64_t at) {
  const std::size_t m = top();
  if (!on_ || m == kMessageCount || slots_[m].shown) return;
  const std::uint64_t durations[kMessageCount] = {cfg_.info_ticks, cfg_.low_battery_ticks,
                                                  kNoDeadline, cfg_.prompt_ticks};
  slots_[m].shown = true;
  slots_[m].until = durations[m] == kNoDeadline ? kNoDeadline : at + durations[m];
}

// --- Presses ------------------------------------------------------------------------------------

UiResult UiModel::on_press(ButtonId id, std::uint64_t at) {
  hold_consumed_ = true;      // unless it turns out to be a level step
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
  refresh(now_);
  compose(now_);
  result.view_changed = result.view_changed || redraw_needed(before, view_);
  result.brightness_changed = before.brightness != view_.brightness;
  return result;
}

void UiModel::compose(std::uint64_t at) {
  constexpr UiScreen kMessageScreen[kMessageCount] = {UiScreen::Info, UiScreen::LowBattery,
                                                      UiScreen::CheckLevel, UiScreen::LevelPrompt};
  const std::size_t m = top();
  if (!on_) {
    view_.screen = UiScreen::Off;
    view_.brightness = UiBrightness::Off;
  } else {
    view_.screen = m == kMessageCount ? UiScreen::Ride : kMessageScreen[m];
    view_.brightness = at < full_until_ ? UiBrightness::Full : UiBrightness::Dim;
  }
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
  if (shown == 0) return bootloader_at_ - cfg_.countdown_ticks;
  return bootloader_at_ - static_cast<std::uint64_t>(shown - 1) * kTicksPerSecond;
}

}  // namespace xbike
