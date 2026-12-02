#pragma once
// The one event queue into the app thread (docs/firmware-architecture.md 3.1 rule 2, 3.3).
//
// Producers: the reed's and buttons' settle timers (and their other posting paths), BLE callbacks,
// battery work, the CHIP thread, the spine's timers. Every producer only posts; nothing else
// touches AppCore. Posting never blocks: a full queue drops the event and counts it in lost(). The
// single consumer is the app thread (app_thread.h).
//
// Time: every event carries a time in now_ticks() units, 64-bit ticks of 1/32768 s since boot. It
// is the kernel uptime itself (CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768, asserted in event_queue.cpp),
// so the core's kTicksPerSecond and the kernel's ticks are the same unit. Most events carry
// now_ticks() at the moment they are posted. ReedEdge and ButtonEdge from a settle timer carry the
// time of their burst's FIRST edge, taken in the GPIO ISR, and are posted up to the settle time (at
// most the burst cap, CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US) later (adapters/edge_settle.h). So
// times in the queue are NOT always in order: a Tick posted in between carries a later time than
// the edge behind it. The core allows for that (xbike/activity.h late_pulse_ticks; button.h takes an
// older stamp as the newest).
//
// Storage (R6): the k_msgq holds 16-byte PackedEvents (event_pack.h), not 96-byte Events. A Boot,
// which only tests post (main() hands it to the core directly), waits in one side slot: a second
// Boot posted before the first was taken is dropped and counted like a full queue.
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include <cstdint>
#include <type_traits>

#include <xbike/app_events.h>

#include "event_pack.h"

namespace xbike::app {

static_assert(std::is_trivially_copyable_v<Event>, "events are copied byte-wise through k_msgq");

// Ticks of 1/32768 s since boot (k_uptime_ticks()). Callable from any context, ISRs included.
std::uint64_t now_ticks();

// Define the k_msgq that backs an EventQueue: XBIKE_EVENT_MSGQ_DEFINE(my_msgq, 8);
#define XBIKE_EVENT_MSGQ_DEFINE(name, depth) \
	K_MSGQ_DEFINE(name, sizeof(::xbike::app::PackedEvent), (depth), alignof(::xbike::app::PackedEvent))

class EventQueue {
 public:
	explicit constexpr EventQueue(k_msgq *q) : q_(q) {}

	// Any context. K_NO_WAIT: false (and lost() + 1) when the queue is full.
	bool post(const Event &e);
	// Same, for interrupt handlers; asserts (debug builds) that it really runs in an ISR.
	bool post_from_isr(const Event &e);
	// Consumer side (app thread only). false on timeout.
	bool take(Event &out, k_timeout_t timeout);

	std::uint32_t lost() const { return static_cast<std::uint32_t>(atomic_get(&lost_)); }
	std::uint32_t used() const { return k_msgq_num_used_get(q_); }

 private:
	k_msgq *q_;
	mutable atomic_t lost_ = ATOMIC_INIT(0);
	atomic_t boot_busy_ = ATOMIC_INIT(0);  // 1 from a Boot's post until its take
	Boot boot_{};
};

// The application's queue (depth CONFIG_XBIKE_EVENT_QUEUE_DEPTH).
EventQueue &event_queue();

// Shorthands for adapters: post into event_queue().
inline bool post_event(const Event &e) { return event_queue().post(e); }
inline bool post_event_from_isr(const Event &e) { return event_queue().post_from_isr(e); }

} // namespace xbike::app
