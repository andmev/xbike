#include "event_queue.h"

#include <xbike/ticks.h>

namespace xbike::app {

// Event timestamps are raw kernel ticks: they must be the core's 1/32768 s unit (3.1 rule 3).
static_assert(CONFIG_SYS_CLOCK_TICKS_PER_SEC == kTicksPerSecond,
	      "set CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768: event times are kernel ticks");

std::uint64_t now_ticks()
{
	return static_cast<std::uint64_t>(k_uptime_ticks());
}

bool EventQueue::post(const Event &e)
{
	const bool boot = e.type == EventType::Boot;
	if (boot) {
		if (!atomic_cas(&boot_busy_, 0, 1)) {
			atomic_inc(&lost_);
			return false;
		}
		boot_ = e.boot;
	}
	const PackedEvent p = pack_event(e);
	if (k_msgq_put(q_, &p, K_NO_WAIT) == 0) {
		return true;
	}
	if (boot) {
		atomic_clear(&boot_busy_);
	}
	atomic_inc(&lost_);
	return false;
}

bool EventQueue::post_from_isr(const Event &e)
{
	__ASSERT(k_is_in_isr(), "post_from_isr outside an ISR");
	return post(e);
}

bool EventQueue::take(Event &out, k_timeout_t timeout)
{
	PackedEvent p;
	if (k_msgq_get(q_, &p, timeout) != 0) {
		return false;
	}
	out = unpack_event(p);
	if (out.type == EventType::Boot) {
		out.boot = boot_;
		atomic_clear(&boot_busy_);
	}
	return true;
}

XBIKE_EVENT_MSGQ_DEFINE(xbike_event_msgq, CONFIG_XBIKE_EVENT_QUEUE_DEPTH);

EventQueue &event_queue()
{
	static EventQueue queue(&xbike_event_msgq);
	return queue;
}

} // namespace xbike::app
