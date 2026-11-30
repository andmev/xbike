#pragma once
// The compact form in which an Event waits in the event queue (R6, docs/perf-ledger.md section 8).
//
// An Event is 96 bytes because of one payload: Boot (crash history, fault fingerprint, journal
// pointer). Every other payload fits in 4 bytes, and Boot never travels through the product's
// queue (main() hands it to the core directly). So the queue holds 16-byte PackedEvents: the
// time, the type and the first 4 bytes of the payload union. A Boot (the simulator tests post one)
// rides in a slot of its own next to the queue (event_queue.cpp). Zephyr-free: host-tested in
// tests/host/test_event_pack.cpp.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <xbike/app_events.h>

namespace xbike::app {

constexpr std::size_t kPackedPayloadSize = 4;

struct PackedEvent {
	std::uint64_t ticks;
	EventType type;
	alignas(4) std::uint8_t payload[kPackedPayloadSize];
};

// Size guards: a new or larger event payload, or a grown PackedEvent, fails the build here.
static_assert(std::is_trivially_copyable_v<PackedEvent>, "copied byte-wise through k_msgq");
static_assert(sizeof(PackedEvent) == 16, "the queue entry grew: check docs/perf-ledger.md section 8");
static_assert(static_cast<int>(EventType::GripEdge) == 12,
	      "a new EventType: add its payload to the checks below (it must fit kPackedPayloadSize, or "
	      "get a side slot like Boot)");
template <typename P> constexpr bool kFitsPacked = sizeof(P) <= kPackedPayloadSize && alignof(P) <= 4;
static_assert(kFitsPacked<ReedEdge> && kFitsPacked<Tick> && kFitsPacked<HomeSetpointWritten> &&
		      kFitsPacked<HomeModeWritten> && kFitsPacked<BleConnected> &&
		      kFitsPacked<BleDisconnected> && kFitsPacked<BleSubscribed> &&
		      kFitsPacked<BatterySample> && kFitsPacked<ThreadState> && kFitsPacked<MatterState> &&
		      kFitsPacked<ButtonEdge> && kFitsPacked<GripEdge>,
	      "an event payload no longer fits the queue entry");
// The payloads all start at the union's address (&e.reed).
static_assert(offsetof(Event, reed) == offsetof(Event, button) &&
		      offsetof(Event, reed) == offsetof(Event, battery) &&
		      offsetof(Event, reed) == offsetof(Event, grip) &&
		      offsetof(Event, reed) == offsetof(Event, boot),
	      "the payload union moved");

// Every type except Boot. The bytes beyond a payload shorter than 4 are copied as they are.
inline PackedEvent pack_event(const Event &e)
{
	PackedEvent p{};
	p.ticks = e.ticks;
	p.type = e.type;
	std::memcpy(p.payload, reinterpret_cast<const unsigned char *>(&e) + offsetof(Event, reed),
		    kPackedPayloadSize);
	return p;
}

// The Event a PackedEvent stands for (Boot: the caller fills e.boot from its side slot).
inline Event unpack_event(const PackedEvent &p)
{
	Event e = Event::of(p.ticks, ReedEdge{});
	e.type = p.type;
	std::memcpy(reinterpret_cast<unsigned char *>(&e) + offsetof(Event, reed), p.payload,
		    kPackedPayloadSize);
	return e;
}

} // namespace xbike::app
