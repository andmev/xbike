#include "xbike/button.h"

#include <algorithm>

namespace xbike {
namespace {

constexpr std::size_t other(std::size_t index) { return 1 - index; }
constexpr ButtonId id_of(std::size_t index) { return index == 0 ? ButtonId::Up : ButtonId::Down; }
constexpr std::size_t index_of(ButtonId id) { return id == ButtonId::Up ? 0 : 1; }

}  // namespace

Buttons::Buttons(const ButtonConfig& config) : cfg_(config) {
  cfg_.repeat_period_ticks = std::max<std::uint64_t>(cfg_.repeat_period_ticks, 1);
}

void Buttons::emit(ButtonEvents& out, ButtonEventKind kind, ButtonId id, std::uint64_t at) {
  if (out.count == ButtonEvents::kCapacity) {
    ++dropped_;
    return;
  }
  out.items[out.count++] = ButtonEvent{kind, id, at};
}

ButtonEvents Buttons::on_edge(ButtonId id, bool pressed, std::uint64_t ticks) {
  ButtonEvents out;
  const std::uint64_t t = std::max(ticks, now_);
  advance(t, out);  // settle everything due up to this edge first (U20)
  Key& key = keys_[index_of(id)];
  if (pressed != key.raw) {  // a repeated level means nothing new
    key.raw = pressed;
    key.raw_since = t;
  }
  return out;
}

void Buttons::start_held(ButtonId id) {
  Key& key = keys_[index_of(id)];
  key.raw = true;
  key.stable = true;
  key.raw_since = now_;
  key.phase = Phase::Silent;
}

ButtonEvents Buttons::poll(std::uint64_t now_ticks) {
  ButtonEvents out;
  advance(std::max(now_ticks, now_), out);
  return out;
}

std::uint64_t Buttons::ticks_until_deadline(std::uint64_t now_ticks) const {
  const std::uint64_t due = next_due();
  if (due == kNoDeadline) return kNoDeadline;
  return due > now_ticks ? due - now_ticks : 0;
}

std::uint64_t Buttons::debounce_due(const Key& key) const {
  return key.raw != key.stable ? add_sat(key.raw_since, cfg_.debounce_ticks) : kNoDeadline;
}

std::uint64_t Buttons::phase_due(const Key& key) const {
  return key.phase == Phase::Pending || key.phase == Phase::Holding ? key.timer_at : kNoDeadline;
}

std::uint64_t Buttons::chord_due() const {
  if (chord_stage_ == ChordStage::WaitInfo) return add_sat(chord_since_, cfg_.both_info_ticks);
  if (chord_stage_ == ChordStage::WaitBootloader) {
    return add_sat(chord_since_, cfg_.both_bootloader_ticks);
  }
  return kNoDeadline;
}

std::uint64_t Buttons::next_due() const {
  std::uint64_t due = chord_due();
  for (const Key& key : keys_) due = std::min({due, debounce_due(key), phase_due(key)});
  return due;
}

void Buttons::advance(std::uint64_t to, ButtonEvents& out) {
  // One deadline at a time, oldest first; every handler moves its own deadline past `at`.
  for (std::uint64_t at = next_due(); at != kNoDeadline && at <= to; at = next_due()) {
    step(at, to, out);
  }
  now_ = to;
}

void Buttons::step(std::uint64_t at, std::uint64_t to, ButtonEvents& out) {
  // Debounced level changes go first, so a press confirmed on the very tick a chord window
  // ends still counts as inside the window.
  for (std::size_t i = 0; i < keys_.size(); ++i) {
    Key& key = keys_[i];
    if (debounce_due(key) != at) continue;
    key.stable = key.raw;
    if (key.stable) {
      on_stable_press(i, at);
    } else {
      on_stable_release(i, at, out);
    }
    return;
  }
  for (std::size_t i = 0; i < keys_.size(); ++i) {
    if (phase_due(keys_[i]) != at) continue;
    on_phase_timer(i, at, to, out);
    return;
  }
  on_chord_timer(at, out);
}

void Buttons::on_stable_press(std::size_t index, std::uint64_t at) {
  Key& key = keys_[index];
  Key& mate = keys_[other(index)];
  key.pressed_at = at;
  // The other button is down and live: a Pending one is inside the chord window and loses its
  // press (U9); a Holding one had its press reported already and just stops repeating (U10).
  if (mate.phase == Phase::Pending || mate.phase == Phase::Holding) {
    key.phase = Phase::Chord;
    mate.phase = Phase::Chord;
    chord_since_ = at;
    chord_stage_ = ChordStage::WaitInfo;
    return;
  }
  key.phase = Phase::Pending;
  key.timer_at = add_sat(at, cfg_.chord_window_ticks);
}

void Buttons::on_stable_release(std::size_t index, std::uint64_t at, ButtonEvents& out) {
  Key& key = keys_[index];
  if (key.phase == Phase::Pending) {
    emit(out, ButtonEventKind::Press, id_of(index), at);  // a tap shorter than the window
  } else if (key.phase == Phase::Chord) {
    emit(out, ButtonEventKind::BothReleased, id_of(index), at);
    keys_[other(index)].phase = Phase::Silent;
    chord_stage_ = ChordStage::Done;
  }
  key.phase = Phase::Idle;
}

void Buttons::on_phase_timer(std::size_t index, std::uint64_t at, std::uint64_t to,
                             ButtonEvents& out) {
  Key& key = keys_[index];
  if (key.phase == Phase::Pending) {
    emit(out, ButtonEventKind::Press, id_of(index), at);
    key.phase = Phase::Holding;
    key.timer_at = add_sat(key.pressed_at, cfg_.repeat_delay_ticks);
    return;
  }
  if (at - key.pressed_at >= cfg_.max_hold_ticks) {
    key.phase = Phase::Silent;  // stuck (U14): silent until released
    return;
  }
  emit(out, ButtonEventKind::Repeat, id_of(index), at);
  key.timer_at = add_sat(at, cfg_.repeat_period_ticks);
  if (key.timer_at <= to) key.timer_at = add_sat(to, cfg_.repeat_period_ticks);  // no catch-up
}

void Buttons::on_chord_timer(std::uint64_t at, ButtonEvents& out) {
  if (chord_stage_ == ChordStage::WaitInfo) {
    emit(out, ButtonEventKind::BothHeld2s, ButtonId::Up, at);
    chord_stage_ = ChordStage::WaitBootloader;
  } else {
    emit(out, ButtonEventKind::BothHeld10s, ButtonId::Up, at);
    chord_stage_ = ChordStage::Done;
  }
}

}  // namespace xbike
