#include "pullup_policy.h"

namespace xbike::app {

ReedPullDecision ReedPullupPolicy::start(bool closed, std::uint64_t now)
{
	mode_ = ReedPullMode::Normal;
	line_closed_ = false;
	next_timer_ = kNoDeadline;
	return on_edge(closed, now);
}

ReedPullDecision ReedPullupPolicy::on_edge(bool closed, std::uint64_t ticks)
{
	if (mode_ == ReedPullMode::Parked) {
		return decision(false);
	}
	line_closed_ = closed;
	if (closed) {
		// A second closing edge without an opening between (a missed bounce) restarts the
		// clock: the line may have opened unseen, so parking only gets later, never earlier.
		closed_since_ = ticks;
		next_timer_ = add_sat(ticks, park_after_);
	} else {
		next_timer_ = kNoDeadline;
	}
	return decision(false);
}

ReedPullDecision ReedPullupPolicy::on_timer(bool closed, std::uint64_t now)
{
	if (mode_ == ReedPullMode::Parked) {
		if (closed) {
			next_timer_ = add_sat(now, sample_period_);
			return decision(false);
		}
		mode_ = ReedPullMode::Normal;
		line_closed_ = false;
		next_timer_ = kNoDeadline;
		return decision(true);
	}
	if (!line_closed_) {
		next_timer_ = kNoDeadline;  // a stale timer: the line opened since it was armed
		return decision(false);
	}
	if (!closed) {
		// Read open: the opening edge is on its way from the ISR. Stay; nothing to time.
		line_closed_ = false;
		next_timer_ = kNoDeadline;
		return decision(false);
	}
	if (elapsed_ticks(now, closed_since_) >= park_after_) {
		mode_ = ReedPullMode::Parked;
		next_timer_ = add_sat(now, sample_period_);
		return decision(false);
	}
	// Early (or time went backwards): wait for the original deadline.
	next_timer_ = add_sat(closed_since_, park_after_);
	return decision(false);
}

}  // namespace xbike::app
