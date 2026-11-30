#include "xbike/grip_touch.h"

namespace xbike {

namespace {
GripConfig made_safe(GripConfig c) {
  if (c.pulses_to_touch < 2) c.pulses_to_touch = 2;
  if (c.max_spacing_ticks < c.min_spacing_ticks) c.max_spacing_ticks = c.min_spacing_ticks;
  if (c.release_ticks <= c.max_spacing_ticks) c.release_ticks = c.max_spacing_ticks + 1U;
  return c;
}
}  // namespace

GripTouch::GripTouch(const GripConfig& config) : cfg_(made_safe(config)) {}

std::uint64_t GripTouch::advance(std::uint64_t ticks) {
  if (ticks > now_) now_ = ticks;
  return now_;
}

bool GripTouch::release_due() const {
  return touched_ && now_ - last_pulse_ >= cfg_.release_ticks;
}

GripResult GripTouch::poll(std::uint64_t now_ticks) {
  advance(now_ticks);
  if (!release_due()) return {};
  touched_ = false;
  run_ = 0;
  return {GripEvent::Released, false};
}

GripResult GripTouch::on_edge(bool low, std::uint64_t ticks) {
  const std::uint64_t t = advance(ticks);
  const GripResult released = poll(t);
  const bool fall = low && !line_low_;
  line_low_ = low;
  if (!fall) return released;

  const std::uint64_t spacing = t - last_pulse_;  // last_pulse_ <= now_ == t
  const bool in_window =
      have_pulse_ && spacing >= cfg_.min_spacing_ticks && spacing <= cfg_.max_spacing_ticks;
  if (!in_window) {
    run_ = 1;
  } else if (run_ < cfg_.pulses_to_touch) {
    ++run_;
  }
  have_pulse_ = true;
  last_pulse_ = t;
  // A Released just now means this pulse came more than release_ticks > max spacing after the last
  // one: it starts a run of 1 (< 2 <= pulses_to_touch), so no Touched in the same call.
  if (touched_ || run_ < cfg_.pulses_to_touch) return released;

  touched_ = true;
  return {GripEvent::Touched, !celebrated_ || t - last_celebration_ >= cfg_.cooldown_ticks};
}

void GripTouch::celebrated(std::uint64_t ticks) {
  celebrated_ = true;
  last_celebration_ = advance(ticks);
}

std::uint64_t GripTouch::ticks_until_deadline(std::uint64_t now_ticks) const {
  if (!touched_) return kNoDeadline;
  const std::uint64_t due = add_sat(last_pulse_, cfg_.release_ticks);
  if (due == kNoDeadline) return kNoDeadline;
  return due > now_ticks ? due - now_ticks : 0;
}

void GripTouch::reset() {
  run_ = 0;
  line_low_ = false;
  have_pulse_ = false;
  touched_ = false;
}

}  // namespace xbike
