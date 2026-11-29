#include "ble_logic.h"

namespace xbike::app::ble {

// ---- Links -----------------------------------------------------------------------------------

bool Links::connect(std::size_t index)
{
	if (index >= kMaxLinks || slots_[index].used) {
		return false;
	}
	slots_[index] = Slot{true, false, false};
	return true;
}

bool Links::disconnect(std::size_t index)
{
	if (index >= kMaxLinks || !slots_[index].used) {
		return false;
	}
	slots_[index] = Slot{};
	return true;
}

bool Links::subscribe(std::size_t index, Channel ch, bool enabled)
{
	if (index >= kMaxLinks || !slots_[index].used) {
		return false;
	}
	if (ch == Channel::Csc) {
		slots_[index].csc = enabled;
	} else {
		slots_[index].cps = enabled;
	}
	return true;
}

bool Links::connected(std::size_t index) const
{
	return index < kMaxLinks && slots_[index].used;
}

bool Links::wants(std::size_t index, Channel ch) const
{
	if (!connected(index)) {
		return false;
	}
	return ch == Channel::Csc ? slots_[index].csc : slots_[index].cps;
}

std::uint8_t Links::targets(Channel ch) const
{
	std::uint8_t mask = 0;
	for (std::size_t i = 0; i < kMaxLinks; ++i) {
		if (wants(i, ch)) {
			mask = static_cast<std::uint8_t>(mask | (1u << i));
		}
	}
	return mask;
}

std::size_t Links::count() const
{
	std::size_t n = 0;
	for (const Slot &s : slots_) {
		n += s.used ? 1 : 0;
	}
	return n;
}

// ---- AdvEngine -------------------------------------------------------------------------------

void AdvEngine::command_start(std::uint16_t interval_units)
{
	want_ = true;
	want_interval_ = interval_units;
}

void AdvEngine::command_stop()
{
	want_ = false;
}

void AdvEngine::on_connected()
{
	running_ = false;
	running_interval_ = 0;
	++epoch_;
}

AdvAction AdvEngine::next(std::size_t links) const
{
	AdvAction a;
	a.epoch = epoch_;
	if (!want_) {
		if (running_) {
			a.kind = AdvAction::Kind::Stop;
		}
		return a;
	}
	if (running_) {
		if (running_interval_ != want_interval_) {
			a.kind = AdvAction::Kind::Stop;  // new interval: stop, then start again
		}
		return a;
	}
	if (links >= max_links_) {
		return a;  // no free connection object: the next recycled connection kicks us
	}
	a.kind = AdvAction::Kind::Start;
	a.interval_units = want_interval_;
	return a;
}

std::uint32_t AdvEngine::on_result(const AdvAction &action, BtResult result)
{
	switch (action.kind) {
	case AdvAction::Kind::None:
		return 0;
	case AdvAction::Kind::Stop:
		if (result == BtResult::Ok) {
			running_ = false;
			running_interval_ = 0;
			return 0;
		}
		return kRetryMs;
	case AdvAction::Kind::Start:
		break;
	}
	if (result == BtResult::Ok || result == BtResult::Already) {
		if (action.epoch != epoch_) {
			// A central connected while the start was in flight: the advertiser it started has
			// already ended. Stay "not running" so the caller starts it again.
			return 0;
		}
		running_ = true;
		// Already: it runs, but with parameters we did not set here; 0 forces a restart.
		running_interval_ = result == BtResult::Ok ? action.interval_units : 0;
		return 0;
	}
	if (start_failures_ != UINT32_MAX) {
		++start_failures_;
	}
	// NoMemory usually means a connection object is not recycled yet (the recycled callback
	// kicks us), but retry on a timer as well so a missed kick can never stop advertising.
	return kRetryMs;
}

// ---- NotifyStats -----------------------------------------------------------------------------

void NotifyStats::record(BtResult r)
{
	switch (r) {
	case BtResult::Ok:
		++sent_;
		break;
	case BtResult::NotConnected:
		++not_connected_;
		break;
	case BtResult::NoMemory:
		++no_memory_;
		break;
	case BtResult::Already:
	case BtResult::Other:
		++other_;
		break;
	}
}

} // namespace xbike::app::ble
