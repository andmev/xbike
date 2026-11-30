// Edges of the Zephyr-free adapter logic that the mutation campaign found unpinned
// (docs/mutation-report.md): BLE link and advertising bookkeeping, the diagnostics record, the retained
// reset record, the reed pull-up policy.
#include <cstdint>
#include <cstring>

#include "ble/ble_logic.h"
#include "ble/diagnostics.h"
#include "reed/pullup_policy.h"
#include "third_party/doctest.h"
#include "watchdog/reset_logic.h"

using namespace xbike;
using namespace xbike::app;

TEST_CASE("adapter edges: three connection slots (= CONFIG_BT_MAX_CONN), a fourth index is refused")
{
	ble::Links l;
	CHECK(ble::kMaxLinks == 3);
	CHECK(l.connect(0));
	CHECK(l.connect(1));
	CHECK(l.connect(2));
	CHECK_FALSE(l.connect(3));
	CHECK(l.count() == 3);
}

TEST_CASE("adapter edges: B4 a failed start or stop is retried after exactly 1 s")
{
	ble::AdvEngine e;
	CHECK(ble::AdvEngine::kRetryMs == 1000);
	e.command_start(32);
	const ble::AdvAction start = e.next(0);
	CHECK(e.on_result(start, ble::BtResult::Other) == 1000);
	CHECK(e.on_result(e.next(0), ble::BtResult::Ok) == 0);
	e.command_stop();
	const ble::AdvAction stop = e.next(0);
	REQUIRE(stop.kind == ble::AdvAction::Kind::Stop);
	CHECK(e.on_result(stop, ble::BtResult::Other) == 1000);
}

TEST_CASE("adapter edges: the running interval is 0 when nothing runs, unknown, or after a connection")
{
	ble::AdvEngine e;
	CHECK(e.running_interval() == 0);
	const ble::AdvAction idle = e.next(0);
	CHECK(idle.kind == ble::AdvAction::Kind::None);
	CHECK(idle.interval_units == 0);
	e.command_start(32);
	REQUIRE(e.on_result(e.next(0), ble::BtResult::Ok) == 0);
	CHECK(e.running_interval() == 32);
	e.on_connected();  // a legacy advertiser stops at the connection
	CHECK_FALSE(e.running());
	CHECK(e.running_interval() == 0);
	e.on_result(e.next(1), ble::BtResult::Already);  // runs, with parameters we did not set
	CHECK(e.running());
	CHECK(e.running_interval() == 0);
	e.command_stop();
	REQUIRE(e.on_result(e.next(1), ble::BtResult::Ok) == 0);
	CHECK_FALSE(e.running());
	CHECK(e.running_interval() == 0);
}

TEST_CASE("adapter edges: every connection makes a start in flight stale, also the second one")
{
	ble::AdvEngine e;
	e.command_start(32);
	for (int i = 0; i < 2; ++i) {
		CAPTURE(i);
		const ble::AdvAction start = e.next(0);
		REQUIRE(start.kind == ble::AdvAction::Kind::Start);
		e.on_connected();
		e.on_result(start, ble::BtResult::Ok);
		CHECK_FALSE(e.running());
	}
}

TEST_CASE("adapter edges: the diagnostics record's reserved bytes are 0")
{
	ble::DiagnosticsStatus s;
	s.info.reset_reason = 3;
	std::uint8_t out[ble::kStatusSize];
	std::memset(out, 0xAA, sizeof out);
	ble::encode_status(s, out);
	CHECK(out[0] == ble::kStatusLayoutVersion);
	CHECK(out[1] == 3);
	CHECK(out[2] == 0);
	CHECK(out[3] == 0);
}

TEST_CASE("adapter edges: the retained record keeps its magic (\"XBWD\") and checks every byte")
{
	// A firmware update keeps retained RAM: the next firmware must read the previous one's record.
	CHECK(wdt::kRetainedMagic == ((std::uint32_t{'X'} << 24) | (std::uint32_t{'B'} << 16) |
				      (std::uint32_t{'W'} << 8) | std::uint32_t{'D'}));
	wdt::Retained r{};
	r.uptime_s = 1234;
	wdt::retained_seal(r);
	const std::uint32_t sum = wdt::retained_checksum(r);
	auto *bytes = reinterpret_cast<std::uint8_t *>(&r);
	for (std::size_t i = 0; i < offsetof(wdt::Retained, checksum); ++i) {
		CAPTURE(i);
		bytes[i] ^= 0x01;
		CHECK(wdt::retained_checksum(r) != sum);
		bytes[i] ^= 0x01;
	}
}

TEST_CASE("adapter edges: a reset without a recorded fault reports no fingerprint")
{
	wdt::Retained r{};
	r.uptime_s = 77;
	wdt::retained_seal(r);
	const wdt::BootDecision d = wdt::retained_on_boot(r, wdt::kCausePin);
	CHECK(d.reason == ResetReason::Pin);
	CHECK(d.previous_uptime_s == 77);
	CHECK_FALSE(d.fault_valid);
	CHECK(d.fault_pc == 0);
	CHECK(d.fault_lr == 0);
	CHECK(d.fault_reason == 0);
	wdt::Retained junk;
	std::memset(&junk, 0x5A, sizeof junk);
	const wdt::BootDecision cold = wdt::retained_on_boot(junk, wdt::kCausePin);
	CHECK(cold.previous_uptime_s == 0);
	CHECK(cold.short_resets == 0);
}

TEST_CASE("adapter edges: R15 after leaving Parked a stale timer does not park again")
{
	constexpr std::uint64_t kS = kTicksPerSecond;
	ReedPullupPolicy p;
	p.start(false, 0);
	p.on_edge(true, kS);
	REQUIRE(p.on_timer(true, kS + kReedParkAfterTicks).mode == ReedPullMode::Parked);
	const ReedPullDecision out = p.on_timer(false, kS + kReedParkAfterTicks + kReedSamplePeriodTicks);
	REQUIRE(out.mode == ReedPullMode::Normal);
	REQUIRE(out.report_open);
	CHECK(out.next_timer == kNoDeadline);
	// A timer that fires anyway (armed before) while the line reads closed again, before its edge:
	const ReedPullDecision stale = p.on_timer(true, kS + kReedParkAfterTicks + 2 * kReedSamplePeriodTicks);
	CHECK(stale.mode == ReedPullMode::Normal);
	CHECK(stale.next_timer == kNoDeadline);
}

TEST_CASE("adapter edges: a stale timer after the line opened disarms the timer")
{
	constexpr std::uint64_t kS = kTicksPerSecond;
	ReedPullupPolicy p;
	p.start(false, 0);
	p.on_edge(true, kS);
	p.on_edge(false, kS + kS / 10);
	const ReedPullDecision d = p.on_timer(false, kS + kReedParkAfterTicks);
	CHECK(d.mode == ReedPullMode::Normal);
	CHECK(d.next_timer == kNoDeadline);
}
