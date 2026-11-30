// The event queue's compact entry (src/event_pack.h, R6): every event type except Boot survives
// pack -> unpack exactly, payload, type and time.
#include "third_party/doctest.h"

#include "event_pack.h"

using namespace xbike;
using namespace xbike::app;

namespace {

Event round_trip(const Event& e) { return unpack_event(pack_event(e)); }

}  // namespace

TEST_CASE("event_pack: the queue entry is 16 bytes, a sixth of an Event") {
  CHECK(sizeof(PackedEvent) == 16);
  CHECK(sizeof(Event) >= 6 * sizeof(PackedEvent));
}

TEST_CASE("event_pack: every payload but Boot round-trips") {
  constexpr std::uint64_t t = 0x0123456789ABCDEFull;

  Event e = round_trip(Event::of(t, ReedEdge{true}));
  CHECK(e.type == EventType::ReedEdge);
  CHECK(e.ticks == t);
  CHECK(e.reed.closed);
  CHECK_FALSE(round_trip(Event::of(t, ReedEdge{false})).reed.closed);

  e = round_trip(Event::of(t, Tick{TickKind::Deadline}));
  CHECK(e.type == EventType::Tick);
  CHECK(e.tick.kind == TickKind::Deadline);

  e = round_trip(Event::of(t, HomeSetpointWritten{-1234, LevelSource::Device}));
  CHECK(e.type == EventType::HomeSetpointWritten);
  CHECK(e.setpoint.centi_degrees == -1234);
  CHECK(e.setpoint.source == LevelSource::Device);

  e = round_trip(Event::of(t, HomeModeWritten{0xA5}));
  CHECK(e.type == EventType::HomeModeWritten);
  CHECK(e.mode.mode == 0xA5);

  e = round_trip(Event::of(t, BleConnected{0xBEEF}));
  CHECK(e.type == EventType::BleConnected);
  CHECK(e.connected.conn == 0xBEEF);

  e = round_trip(Event::of(t, BleDisconnected{0xCAFE}));
  CHECK(e.type == EventType::BleDisconnected);
  CHECK(e.disconnected.conn == 0xCAFE);

  e = round_trip(Event::of(t, BleSubscribed{0x0102, BleCharacteristic::Battery, true}));
  CHECK(e.type == EventType::BleSubscribed);
  CHECK(e.subscribed.conn == 0x0102);
  CHECK(e.subscribed.which == BleCharacteristic::Battery);
  CHECK(e.subscribed.enabled);

  e = round_trip(Event::of(t, BatterySample{4171, true, true}));
  CHECK(e.type == EventType::BatterySample);
  CHECK(e.battery.millivolts == 4171);
  CHECK(e.battery.usb_present);
  CHECK(e.battery.charging);
  e = round_trip(Event::of(t, BatterySample{3299, false, true}));
  CHECK_FALSE(e.battery.usb_present);
  CHECK(e.battery.charging);

  e = round_trip(Event::of(t, ThreadState{ThreadLink::Attached}));
  CHECK(e.type == EventType::ThreadState);
  CHECK(e.thread.link == ThreadLink::Attached);

  e = round_trip(Event::of(t, MatterState{MatterPhase::InitFailed}));
  CHECK(e.type == EventType::MatterState);
  CHECK(e.matter.phase == MatterPhase::InitFailed);

  e = round_trip(Event::of(t, ButtonEdge{ButtonId::Down, true}));
  CHECK(e.type == EventType::ButtonEdge);
  CHECK(e.button.button == ButtonId::Down);
  CHECK(e.button.pressed);
}

TEST_CASE("event_pack: a Boot keeps its type and time (the payload rides in the queue's side slot)") {
  Boot b{};
  b.battery_mv = 3900;
  const Event e = round_trip(Event::of(77, b));
  CHECK(e.type == EventType::Boot);
  CHECK(e.ticks == 77);
}
