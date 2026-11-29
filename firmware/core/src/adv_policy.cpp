#include "xbike/adv_policy.h"

namespace xbike {

std::uint16_t AdvPolicy::interval_units() const {
  switch (mode_) {
    case AdvMode::Fast:
      return cfg_.fast_interval_units;
    case AdvMode::Slow:
      return cfg_.slow_interval_units;
    case AdvMode::Off:
      break;
  }
  return 0;
}

// Moves to `wanted`; `force` reports a change even when the mode is the same (a restart).
AdvUpdate AdvPolicy::settle(AdvMode wanted, std::uint64_t ticks, bool force) {
  AdvUpdate u;
  if (wanted == AdvMode::Fast && (force || mode_ != AdvMode::Fast)) fast_start_ = ticks;
  u.changed = force || wanted != mode_;
  mode_ = wanted;
  u.mode = mode_;
  u.interval_units = interval_units();
  return u;
}

AdvUpdate AdvPolicy::on_activity_started(std::uint64_t ticks) {
  if (active_) return settle(mode_, ticks, false);
  active_ = true;
  drop_requested_ = false;
  return settle(conns_ < cfg_.max_connections ? AdvMode::Fast : AdvMode::Off, ticks, false);
}

AdvUpdate AdvPolicy::on_activity_stopped(std::uint64_t ticks) {
  active_ = false;
  AdvUpdate u = settle(AdvMode::Off, ticks, false);
  // Once asked, do not ask again for the same links.
  u.disconnect_all = conns_ > 0 && !drop_requested_;
  drop_requested_ = drop_requested_ || conns_ > 0;
  return u;
}

AdvUpdate AdvPolicy::on_connected(std::uint64_t ticks) {
  if (conns_ < UINT8_MAX) ++conns_;
  if (active_ && conns_ >= cfg_.max_connections) return settle(AdvMode::Off, ticks, false);
  return settle(mode_, ticks, false);
}

AdvUpdate AdvPolicy::on_disconnected(std::uint64_t ticks) {
  if (conns_ > 0) --conns_;
  if (conns_ == 0) drop_requested_ = false;
  if (active_ && conns_ < cfg_.max_connections) return settle(AdvMode::Fast, ticks, true);
  return settle(mode_, ticks, false);
}

AdvUpdate AdvPolicy::poll(std::uint64_t now_ticks) {
  if (mode_ == AdvMode::Fast && elapsed_ticks(now_ticks, fast_start_) >= cfg_.fast_duration_ticks) {
    return settle(AdvMode::Slow, now_ticks, false);
  }
  return settle(mode_, now_ticks, false);
}

std::uint64_t AdvPolicy::ticks_until_deadline(std::uint64_t now_ticks) const {
  if (mode_ != AdvMode::Fast) return kNoDeadline;
  const std::uint64_t deadline = fast_start_ + cfg_.fast_duration_ticks;
  return deadline > now_ticks ? deadline - now_ticks : 0;
}

}  // namespace xbike
