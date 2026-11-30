// AppCore, the rider interface (docs/firmware-architecture.md 3.4.1, 5.3, 5.4, 5.5): button edges
// -> Buttons -> UiModel -> level decisions, and the display.
//
// Every handled event ends in refresh_ui(): the model is walked to the event's time and given the
// fresh status; AppCore::handle then lets DisplayLink tell the display what changed (one frame at most).
// Within an event, each UiResult is carried out before the next button event reaches the model,
// and the model then hears the level actually in use (the set_status() contract of ui_model.h).
#include <algorithm>

#include "xbike/app_core.h"

namespace xbike {

void AppCore::ui_boot(const Boot& b) {
  // U15, U16: a button held at power-up stays silent until it has been released, so holding both
  // through a reset never loops into the bootloader.
  if (b.up_held) buttons_.start_held(ButtonId::Up);
  if (b.down_held) buttons_.start_held(ButtonId::Down);
  if (b.fw_version != nullptr) {
    for (std::size_t i = 0; i + 1 < fw_version_.size() && b.fw_version[i] != '\0'; ++i) {
      fw_version_[i] = b.fw_version[i];  // cut to 15 characters; the last byte stays NUL
    }
  }
  address_tail_ = b.address_tail;
  reset_reason_ = static_cast<std::uint8_t>(b.reset_reason);
  display_.note(ui_.on_boot(now_));  // the boot mark
}

void AppCore::on_button(const ButtonEdge& b, std::uint64_t now, CommandQueue& out) {
  for (const ButtonEvent& ev : buttons_.on_edge(b.button, b.pressed, now)) {
    ui_step(ui_.on_button(ev), now, out);
  }
}

void AppCore::ui_step(const UiResult& r, std::uint64_t now, CommandQueue& out) {
  display_.note(r);
  switch (r.command) {
    case UiCommand::None:
      break;
    case UiCommand::SetLevel:
      // DECISION: safe mode (5.7) shows the level but takes no edits: cadence only, nothing new
      // is trusted or written while the firmware is crashing. The mirror heals at set_status().
      if (!safe_mode_ && rider_level(r.level, LevelSetOrigin::Button, now, out).level_changed &&
          home_available()) {
        report_level(out);  // the optional track shows the same level
      }
      break;
    case UiCommand::ConfirmLevel:
      if (!safe_mode_) confirm_level(now, out);
      break;
    case UiCommand::EnterBootloader:
      // D14: DisplayPower{Off} first, the journal record next, EnterBootloader last of all
      // (request_bootloader, which switches the display off again if it has woken since).
      // The retry Tick is armed first, while the queue has room: next_deadline() is now from here
      // on, so a restart that does not fit this event's queue follows at once.
      bootloader_pending_ = true;
      update_timer(out);
      display_.power_off(out);
      log(JournalType::BootloaderRequested, 0, 0, now, out);
      break;
  }
  display_.note(ui_.set_status(ui_status(), now));
}

// A level the rider chose, with the buttons or (optional track) in Home (5.3): trusted at once
// (ASSUMED), used from the next notification (P4, U21), stored 10 s after the last change and only
// while flash writes are allowed (E6). The one path for every origin.
TrustChange AppCore::rider_level(std::uint8_t level, LevelSetOrigin origin, std::uint64_t now, CommandQueue& out) {
  // P11, U22: the rider may have turned the knob, so a coast in progress no longer tells the level.
  coast_.reset();  // also drops a fit in progress
  const TrustChange c = trust_.on_level_set(level, LevelSource::Rider, now);
  if (c.level_changed) schedule_level_persist(level, now + cfg_.level_persist_delay_ticks);
  if (origin == LevelSetOrigin::Button) {
    // DECISION: button steps are journaled once, when the level settles (service_flash), not per
    // step: a held button makes 4 steps a second and would push older records out of the journal.
    level_journal_pending_ = level_journal_pending_ || c.level_changed;
  } else {
    log(JournalType::LevelSet, level, static_cast<std::uint16_t>(origin), now, out);
  }
  trust_changed(c, now, out);
  return c;
}

// A press that closed LEVEL? or CHECK LEVEL: a rider decision for the level already set (5.3).
void AppCore::confirm_level(std::uint64_t now, CommandQueue& out) {
  // No level, nothing to confirm (the model selects level 1 instead; this guards the contract).
  if (trust_.level() == 0) return;
  if (!trust_.watts_allowed()) {  // CONFLICT: the confirmation is what lets power resume (P12)
    rider_level(trust_.level(), LevelSetOrigin::Confirm, now, out);
    return;
  }
  // DECISION: confirming a level that is already trusted leaves level_trust alone, so a VERIFIED
  // level stays VERIFIED at every ride start. It still counts as a rider decision for the coast
  // check (the knob may have been turned to match the screen) and for the journal: a coast in
  // progress is discarded (P11). DECISION: a fit already running is not: its coast ended before the
  // press, and with level and trust unchanged it counts as it did when the fit ran in one Tick (P13).
  coast_.forget_history();
  log(JournalType::LevelSet, trust_.level(), static_cast<std::uint16_t>(LevelSetOrigin::Confirm), now, out);
}

void AppCore::refresh_ui(std::uint64_t now, CommandQueue& out) {
  for (const ButtonEvent& ev : buttons_.poll(now)) ui_step(ui_.on_button(ev), now, out);
  display_.note(ui_.set_status(ui_status(), now));  // also walks the model's timers to `now`
}

// D14: the display is dark before the restart, whatever the view says now. What does not fit the
// queue is retried at once by the timer (next_deadline()).
bool AppCore::request_bootloader(CommandQueue& out) {
  if (!bootloader_pending_ || !display_.power_off(out)) return false;
  if (!out.push(Command::of(EnterBootloader{}))) return false;
  bootloader_pending_ = false;
  return true;
}

UiStatus AppCore::ui_status() const {
  UiStatus s;
  s.level = trust_.level();
  s.trust = trust_.state();
  s.battery = battery_.state();
  s.battery_percent = static_cast<std::uint8_t>(std::clamp(battery_.percent(), 0, 100));
  s.charging = battery_.is_charging();
  s.ble_connected = any_link();
  s.ble_subscribed = any_subscriber(false) || any_subscriber(true);
  s.cadence_rpm = ride_rpm_;
  s.power_w = ride_watts_;
  s.power_valid = !safe_mode_ && trust_.watts_allowed();
  s.safe_mode = safe_mode_;
  s.fw_version = fw_version_;
  s.battery_mv = battery_.millivolts();
  s.reset_reason = reset_reason_;
  s.address_tail = address_tail_;
  return s;
}

std::uint64_t AppCore::ui_deadline() const {
  const std::uint64_t d = std::min(buttons_.ticks_until_deadline(now_), ui_.ticks_until_deadline(now_));
  return d == kNoDeadline ? kNoDeadline : add_sat(now_, d);
}

}  // namespace xbike
