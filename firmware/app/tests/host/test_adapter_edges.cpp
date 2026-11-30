// Edges of the Zephyr-free adapter logic that the mutation campaign found unpinned
// (docs/mutation-report.md): BLE link and advertising bookkeeping, the diagnostics record, the retained
// reset record, the reed pull-up policy.
#include <cstdint>
#include <cstring>

#include "ble/adv_data.h"
#include "ble/battery_status.h"
#include "ble/ble_address.h"
#include "ble/ble_logic.h"
#include "ble/conn_params.h"
#include "ble/diagnostics.h"
#include "pulse_probe_replay.h"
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

// ---- Bluetooth R7 helpers, the address, the probe replay ------------------------------------------

TEST_CASE("adapter edges: ADG 57.4 a ':' or ';' anywhere in the name is refused, also first")
{
	CHECK_FALSE(ble::valid_local_name(":ab", 3));
	CHECK_FALSE(ble::valid_local_name(";ab", 3));
	CHECK_FALSE(ble::valid_local_name("ab:", 3));
	CHECK(ble::valid_local_name("abc", 3));
}

TEST_CASE("adapter edges: the AD structure walk: offsets, count, types, past the end")
{
	const ble::AdvPayload p = ble::encode_adv_payload("Bike 7", 6, 0);
	CHECK(ble::ad_count(p) == ble::kAdvStructures);
	std::size_t off = 0;
	for (std::size_t i = 0; i < ble::kAdvStructures; ++i) {
		CAPTURE(i);
		CHECK(ble::ad_offset(p, i) == off);
		off += 1 + p.bytes[off];
	}
	CHECK(off == p.len);
	CHECK(ble::ad_offset(p, ble::kAdvStructures) == p.len);
	CHECK(ble::ad_type(p, 0) == ble::kAdTypeFlags);
	CHECK(ble::ad_type(p, ble::kAdvStructures - 1) == ble::kAdTypeNameComplete);
	CHECK(ble::ad_type(p, ble::kAdvStructures) == 0);
}

TEST_CASE("adapter edges: Battery Level Status: equality is per field; the value is 3 bytes")
{
	const ble::BlsPowerState a{};
	for (int f = 0; f < 4; ++f) {
		CAPTURE(f);
		ble::BlsPowerState b{};
		if (f == 0) b.battery_present = true;
		if (f == 1) b.wired = ble::BlsWired::Yes;
		if (f == 2) b.charge_state = ble::BlsChargeState::Charging;
		if (f == 3) b.charge_level = ble::BlsChargeLevel::Low;
		CHECK_FALSE(a == b);
		CHECK(a != b);
	}
	CHECK(ble::kBlsValueSize == 3);  // flags + the 16-bit power state (BLS)
}

TEST_CASE("adapter edges: from 'wired unknown' to 'not wired' is not power going away: wired first")
{
	ble::BlsPowerState from{};
	from.battery_present = true;
	from.wired = ble::BlsWired::Unknown;
	from.charge_state = ble::BlsChargeState::Unknown;
	ble::BlsPowerState to = from;
	to.wired = ble::BlsWired::No;
	to.charge_state = ble::BlsChargeState::DischargingActive;
	const ble::BlsSetOrder o = ble::bls_set_order(from, to);
	REQUIRE(o.count == 2);
	CHECK(o.fields[0] == ble::kBlsWired);
	CHECK(o.fields[1] == ble::kBlsChargeState);
}

TEST_CASE("adapter edges: connection parameter rules at their exact limits")
{
	// C6: a minimum of exactly 2 s (1600 x 1.25 ms) is allowed.
	CHECK((ble::general_violations({1600, 1612, 0, 1800}) & ble::kRuleMinAtMost2s) == 0);
	CHECK((ble::general_violations({1612, 1624, 0, 1800}) & ble::kRuleMinAtMost2s) != 0);
	// C8 / C12: the "max == min == 15 / 30 ms" exception needs both, not either.
	CHECK((ble::general_violations({24, 12, 0, 600}) & ble::kRuleMaxAtLeastMinPlus15ms) != 0);
	CHECK((ble::general_violations({12, 12, 0, 600}) & ble::kRuleMaxAtLeastMinPlus15ms) == 0);
	CHECK((ble::watch_violations({48, 24, 0, 600}) & ble::kRuleWatchMaxAtLeastMinPlus30ms) != 0);
	CHECK((ble::watch_violations({24, 24, 0, 600}) & ble::kRuleWatchMaxAtLeastMinPlus30ms) == 0);
	// Core spec: max == min is allowed (only max < min is not).
	CHECK((ble::general_violations({24, 24, 0, 600}) & ble::kRuleMaxNotBelowMin) == 0);
	CHECK((ble::general_violations({24, 12, 0, 600}) & ble::kRuleMaxNotBelowMin) != 0);
	CHECK(ble::kRecommendedLatency == 4);  // "may skip up to four empty connection events"
}

TEST_CASE("adapter edges: B7 a static random address checks all six bytes; the repair flips bit 0 of byte 0")
{
	CHECK(ble::is_static_random({0x00, 0x05, 0x00, 0x00, 0x00, 0xC0}));
	CHECK(ble::is_static_random({0xFF, 0xFF, 0xFF, 0xFF, 0xFE, 0xFF}));
	const ble::BtAddress zero = ble::to_static_random({0, 0, 0, 0, 0, 0});
	CHECK(zero == ble::BtAddress{0x01, 0x00, 0x00, 0x00, 0x00, 0xC0});
	const ble::BtAddress ones = ble::to_static_random({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
	CHECK(ones == ble::BtAddress{0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("adapter edges: the probe replay ends with the final hold at exactly the event count")
{
	const probe::ReplayEvent last = probe::replay_event(probe::kReplayBursts * probe::kReplayEventsPerBurst);
	CHECK(last.at_ms == probe::kReplayBursts * probe::kReplayBurstPeriodMs);
	CHECK(last.level);
	CHECK(last.burst == probe::kReplayBursts + 1);
	CHECK(last.first_of_burst);
	const probe::ReplayEvent before = probe::replay_event(probe::kReplayBursts * probe::kReplayEventsPerBurst - 1);
	CHECK(before.burst == probe::kReplayBursts);
	CHECK_FALSE(before.level);
}

TEST_CASE("adapter edges: index 3 is refused for disconnect and subscribe as for connect")
{
	ble::Links l;
	REQUIRE(l.connect(2));
	CHECK_FALSE(l.disconnect(3));
	CHECK_FALSE(l.subscribe(3, ble::Channel::Csc, true));
	CHECK_FALSE(l.connected(3));
	CHECK(l.count() == 1);
}

TEST_CASE("adapter edges: a successful stop forgets the interval; a failed stop is not a start failure")
{
	ble::AdvEngine e;
	e.command_start(32);
	REQUIRE(e.on_result(e.next(0), ble::BtResult::Ok) == 0);
	REQUIRE(e.running_interval() == 32);
	e.command_stop();
	const ble::AdvAction stop = e.next(0);
	CHECK(e.on_result(stop, ble::BtResult::Other) == ble::AdvEngine::kRetryMs);
	CHECK(e.start_failures() == 0);
	CHECK(e.running());
	CHECK(e.on_result(e.next(0), ble::BtResult::Ok) == 0);
	CHECK_FALSE(e.running());
	CHECK(e.running_interval() == 0);
}
