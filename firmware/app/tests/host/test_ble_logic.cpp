// Decision logic of the ble_cycling adapter: ble/ble_logic.h (edge cases B1, B2, B3, B4, B11).
#include <cstdint>

#include "ble_logic.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;
using Kind = AdvAction::Kind;

// ---- Links: who gets which notification ------------------------------------------------------

TEST_CASE("links: nobody connected, nobody notified")
{
	Links l;
	CHECK(l.count() == 0);
	CHECK(l.targets(Channel::Csc) == 0);
	CHECK(l.targets(Channel::Cps) == 0);
}

TEST_CASE("links: a connection without a subscription gets nothing")
{
	Links l;
	CHECK(l.connect(0));
	CHECK(l.count() == 1);
	CHECK(l.connected(0));
	CHECK(l.targets(Channel::Csc) == 0);
	CHECK(l.targets(Channel::Cps) == 0);
}

TEST_CASE("links: B2, two Watches, one subscribed only to CSC, each receives its own")
{
	Links l;
	REQUIRE(l.connect(0));
	REQUIRE(l.connect(2));
	CHECK(l.subscribe(0, Channel::Csc, true));
	CHECK(l.subscribe(2, Channel::Csc, true));
	CHECK(l.subscribe(2, Channel::Cps, true));
	CHECK(l.targets(Channel::Csc) == 0b101);
	CHECK(l.targets(Channel::Cps) == 0b100);
	CHECK(l.wants(0, Channel::Csc));
	CHECK(!l.wants(0, Channel::Cps));

	CHECK(l.subscribe(2, Channel::Csc, false));  // unsubscribe one channel only
	CHECK(l.targets(Channel::Csc) == 0b001);
	CHECK(l.targets(Channel::Cps) == 0b100);
}

TEST_CASE("links: subscriptions die with the link; a reused slot starts clean")
{
	Links l;
	REQUIRE(l.connect(1));
	REQUIRE(l.subscribe(1, Channel::Cps, true));
	CHECK(l.disconnect(1));
	CHECK(l.count() == 0);
	CHECK(l.targets(Channel::Cps) == 0);
	REQUIRE(l.connect(1));
	CHECK(!l.wants(1, Channel::Cps));
}

TEST_CASE("links: invalid indexes and double events are refused without side effects")
{
	Links l;
	CHECK(!l.connect(kMaxLinks));
	CHECK(!l.disconnect(0));
	CHECK(!l.subscribe(0, Channel::Csc, true));  // not connected
	CHECK(!l.subscribe(kMaxLinks, Channel::Csc, true));
	CHECK(!l.wants(kMaxLinks, Channel::Csc));
	REQUIRE(l.connect(0));
	CHECK(!l.connect(0));  // already in use
	CHECK(l.count() == 1);
	for (std::size_t i = 1; i < kMaxLinks; ++i) {
		CHECK(l.connect(i));
	}
	CHECK(l.count() == kMaxLinks);
}

// ---- AdvEngine: the advertising state machine ------------------------------------------------

namespace {
// Runs next()/on_result() until None, answering every call with `r`. Returns the actions.
struct Trace {
	int starts = 0;
	int stops = 0;
	std::uint16_t last_interval = 0;
	std::uint32_t retry_ms = 0;
};
Trace drive(AdvEngine &e, std::size_t links, BtResult r = BtResult::Ok)
{
	Trace t;
	for (int guard = 0; guard < 8; ++guard) {
		const AdvAction a = e.next(links);
		if (a.kind == Kind::None) {
			break;
		}
		if (a.kind == Kind::Start) {
			++t.starts;
			t.last_interval = a.interval_units;
		} else {
			++t.stops;
		}
		t.retry_ms = e.on_result(a, r);
		if (t.retry_ms != 0) {
			break;
		}
	}
	return t;
}
} // namespace

TEST_CASE("adv: idle engine does nothing")
{
	AdvEngine e;
	CHECK(e.next(0).kind == Kind::None);
	CHECK(!e.wanted());
	CHECK(!e.running());
}

TEST_CASE("adv: start runs at the commanded interval, once")
{
	AdvEngine e;
	e.command_start(32);
	const Trace t = drive(e, 0);
	CHECK(t.starts == 1);
	CHECK(t.last_interval == 32);
	CHECK(e.running());
	CHECK(e.running_interval() == 32);
	CHECK(e.next(0).kind == Kind::None);  // idempotent
}

TEST_CASE("adv: an interval change (fast -> slow) is stop + start")
{
	AdvEngine e;
	e.command_start(32);
	drive(e, 0);
	e.command_start(1636);
	const Trace t = drive(e, 0);
	CHECK(t.stops == 1);
	CHECK(t.starts == 1);
	CHECK(t.last_interval == 1636);
	CHECK(e.running_interval() == 1636);
}

TEST_CASE("adv: stop stops; stop when not running does nothing")
{
	AdvEngine e;
	e.command_stop();
	CHECK(e.next(0).kind == Kind::None);
	e.command_start(32);
	drive(e, 0);
	e.command_stop();
	const Trace t = drive(e, 0);
	CHECK(t.stops == 1);
	CHECK(!e.running());
}

TEST_CASE("adv: B3, after a connection the advertiser comes back by itself while slots remain")
{
	AdvEngine e;
	e.command_start(32);
	drive(e, 0);
	e.on_connected();  // the stack ended our connectable advertiser
	CHECK(!e.running());
	const Trace t = drive(e, 1);
	CHECK(t.starts == 1);
	CHECK(t.last_interval == 32);
	CHECK(e.running());
}

TEST_CASE("adv: B11, all slots taken -> no start until a connection object is recycled")
{
	AdvEngine e;
	e.command_start(1636);
	drive(e, 0);
	e.on_connected();
	CHECK(drive(e, kMaxLinks).starts == 0);  // full: wait
	CHECK(!e.running());
	// recycled: one link fewer, same last command
	const Trace t = drive(e, kMaxLinks - 1);
	CHECK(t.starts == 1);
	CHECK(t.last_interval == 1636);
}

TEST_CASE("adv: after a stop command a connection or recycle does not restart")
{
	AdvEngine e;
	e.command_start(32);
	drive(e, 0);
	e.command_stop();
	drive(e, 0);
	e.on_connected();
	CHECK(e.next(0).kind == Kind::None);
	CHECK(e.next(1).kind == Kind::None);
}

TEST_CASE("adv: ENOMEM (connection object not recycled yet) retries after a pause, counts")
{
	AdvEngine e;
	e.command_start(32);
	const Trace t = drive(e, 1, BtResult::NoMemory);
	CHECK(t.starts == 1);
	CHECK(t.retry_ms == AdvEngine::kRetryMs);
	CHECK(!e.running());
	CHECK(e.start_failures() == 1);
	// The retry (or the recycled kick) succeeds: the loop is not broken.
	CHECK(drive(e, 1).starts == 1);
	CHECK(e.running());
}

TEST_CASE("adv: B4, any other start error retries after a pause")
{
	AdvEngine e;
	e.command_start(32);
	CHECK(drive(e, 0, BtResult::Other).retry_ms == AdvEngine::kRetryMs);
	CHECK(drive(e, 0, BtResult::Other).retry_ms == AdvEngine::kRetryMs);
	CHECK(e.start_failures() == 2);
	CHECK(drive(e, 0).starts == 1);
	CHECK(e.running());
}

TEST_CASE("adv: EALREADY counts as running but with unknown parameters, so it is restarted")
{
	AdvEngine e;
	e.command_start(32);
	const AdvAction a = e.next(0);
	REQUIRE(a.kind == Kind::Start);
	CHECK(e.on_result(a, BtResult::Already) == 0);
	CHECK(e.running());
	CHECK(e.start_failures() == 0);
	const Trace t = drive(e, 0);
	CHECK(t.stops == 1);
	CHECK(t.starts == 1);
	CHECK(e.running_interval() == 32);
}

TEST_CASE("adv: a connection during an in-flight start leaves the engine 'not running'")
{
	AdvEngine e;
	e.command_start(32);
	const AdvAction a = e.next(0);
	e.on_connected();  // callback ran between bt_le_adv_start() and on_result()
	CHECK(e.on_result(a, BtResult::Ok) == 0);
	CHECK(!e.running());
	CHECK(drive(e, 1).starts == 1);  // the connected kick restarts it
}

TEST_CASE("adv: a failed stop retries")
{
	AdvEngine e;
	e.command_start(32);
	drive(e, 0);
	e.command_stop();
	CHECK(drive(e, 0, BtResult::Other).retry_ms == AdvEngine::kRetryMs);
	CHECK(e.running());
	CHECK(drive(e, 0).stops == 1);
	CHECK(!e.running());
}

TEST_CASE("adv: on_result of None is a no-op")
{
	AdvEngine e;
	CHECK(e.on_result(AdvAction{}, BtResult::Other) == 0);
	CHECK(e.start_failures() == 0);
}

// ---- NotifyStats: B1 -------------------------------------------------------------------------

TEST_CASE("notify stats: skips are counted per cause, never retried")
{
	NotifyStats s;
	s.record(BtResult::Ok);
	s.record(BtResult::Ok);
	s.record(BtResult::NotConnected);
	s.record(BtResult::NoMemory);
	s.record(BtResult::NoMemory);
	s.record(BtResult::Other);
	s.record(BtResult::Already);
	CHECK(s.sent() == 2);
	CHECK(s.not_connected() == 1);
	CHECK(s.no_memory() == 2);
	CHECK(s.other() == 2);
	CHECK(s.skipped() == 5);
}
