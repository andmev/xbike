// The Zephyr-free logic of the watchdog adapter: watchdog/reset_logic.h (FW2.8).
#include <cstring>

#include "reset_logic.h"
#include "third_party/doctest.h"

using namespace xbike;
using namespace xbike::app::wdt;

namespace {
Retained fresh()
{
	Retained r{};
	retained_reset(r);
	return r;
}
} // namespace

TEST_CASE("reset cause: every hardware reason maps to the core's enum")
{
	CHECK(map_reset_cause(kCausePin, false) == ResetReason::Pin);
	CHECK(map_reset_cause(kCauseWatchdog, false) == ResetReason::Watchdog);
	CHECK(map_reset_cause(kCauseSoftware, false) == ResetReason::Software);
	CHECK(map_reset_cause(kCauseCpuLockup, false) == ResetReason::Fault);
	CHECK(map_reset_cause(kCauseLowPowerWake, false) == ResetReason::WakeUp);
	CHECK(map_reset_cause(kCauseUsb, false) == ResetReason::WakeUp);
	CHECK(map_reset_cause(kCausePor, false) == ResetReason::PowerOn);
	CHECK(map_reset_cause(kCauseBrownout, false) == ResetReason::PowerOn);
	CHECK(map_reset_cause(0, false) == ResetReason::PowerOn);  // nRF52 RESETREAS == 0
	CHECK(map_reset_cause(kCauseDebug, false) == ResetReason::Unknown);
}

TEST_CASE("reset cause: a software reset with a stored fingerprint is a Fault")
{
	CHECK(map_reset_cause(kCauseSoftware, true) == ResetReason::Fault);
	// a fingerprint does not turn a pin reset into a fault
	CHECK(map_reset_cause(kCausePin, true) == ResetReason::Pin);
}

TEST_CASE("reset cause: accumulated bits resolve by priority")
{
	CHECK(map_reset_cause(kCausePin | kCauseWatchdog, false) == ResetReason::Watchdog);
	CHECK(map_reset_cause(kCauseSoftware | kCauseCpuLockup, false) == ResetReason::Fault);
	CHECK(map_reset_cause(kCausePin | kCauseSoftware, false) == ResetReason::Pin);
	CHECK(map_reset_cause(kCausePin | kCauseLowPowerWake, false) == ResetReason::Pin);
}

TEST_CASE("retained: sealed record validates, any change or garbage does not")
{
	Retained r = fresh();
	CHECK(retained_valid(r));
	r.uptime_s = 77;
	CHECK_FALSE(retained_valid(r));  // changed without re-sealing
	retained_seal(r);
	CHECK(retained_valid(r));

	Retained zero{};
	CHECK_FALSE(retained_valid(zero));
	Retained noise;
	std::memset(&noise, 0xA5, sizeof(noise));
	CHECK_FALSE(retained_valid(noise));
	// right magic, wrong checksum
	Retained bad = fresh();
	bad.checksum ^= 1;
	CHECK_FALSE(retained_valid(bad));
}

TEST_CASE("retained: flipping any single bit is detected")
{
	const Retained good = fresh();
	for (std::size_t i = 0; i < sizeof(Retained) * 8; ++i) {
		Retained r = good;
		reinterpret_cast<std::uint8_t *>(&r)[i / 8] ^= static_cast<std::uint8_t>(1u << (i % 8));
		CHECK_FALSE(retained_valid(r));
	}
}

TEST_CASE("boot: a cold start with garbage RAM gives zeros and re-initialises")
{
	Retained r;
	std::memset(&r, 0xFF, sizeof(r));
	const BootDecision d = retained_on_boot(r, kCausePor);
	CHECK(d.reason == ResetReason::PowerOn);
	CHECK(d.previous_uptime_s == 0);
	CHECK_FALSE(d.fault_valid);
	CHECK(d.short_resets == 0);
	CHECK(retained_valid(r));
}

TEST_CASE("boot: a warm reset keeps the previous uptime")
{
	Retained r = fresh();
	r.uptime_s = 321;
	retained_seal(r);
	const BootDecision d = retained_on_boot(r, kCauseWatchdog);
	CHECK(d.reason == ResetReason::Watchdog);
	CHECK(d.previous_uptime_s == 321);
	CHECK(r.uptime_s == 0);  // this boot starts counting from zero
	CHECK(retained_valid(r));
}

TEST_CASE("boot: valid RAM after power-on or System OFF wake is discarded")
{
	for (std::uint32_t cause : {kCausePor, kCauseBrownout, kCauseLowPowerWake, kCauseUsb}) {
		Retained r = fresh();
		r.uptime_s = 500;
		r.short_resets = 3;
		retained_store_fault(r, 1, 2, 3);
		const BootDecision d = retained_on_boot(r, cause);
		CHECK(d.previous_uptime_s == 0);
		CHECK_FALSE(d.fault_valid);
		CHECK(d.short_resets == 0);
		CHECK(r.fault_valid == 0);
	}
}

TEST_CASE("boot: the fault fingerprint survives one reset and is consumed")
{
	Retained r = fresh();
	r.uptime_s = 42;
	retained_seal(r);
	retained_store_fault(r, 0x27ABCu, 0x27DEFu, 4);
	const BootDecision d = retained_on_boot(r, kCauseSoftware);
	CHECK(d.reason == ResetReason::Fault);
	CHECK(d.fault_valid);
	CHECK(d.fault_pc == 0x27ABCu);
	CHECK(d.fault_lr == 0x27DEFu);
	CHECK(d.fault_reason == 4);
	CHECK(d.previous_uptime_s == 42);
	// the next reset no longer reports it
	const BootDecision d2 = retained_on_boot(r, kCauseSoftware);
	CHECK(d2.reason == ResetReason::Software);
	CHECK_FALSE(d2.fault_valid);
}

TEST_CASE("boot: an invalid record after a pin reset is still a Pin reset with zero uptime")
{
	Retained r{};
	const BootDecision d = retained_on_boot(r, kCausePin);
	CHECK(d.reason == ResetReason::Pin);
	CHECK(d.previous_uptime_s == 0);
	CHECK(d.short_resets == 0);
}

TEST_CASE("slow resets: only RESET-pin resets after 2..10 s count")
{
	CHECK(update_short_resets(0, ResetReason::Pin, 2) == 1);
	CHECK(update_short_resets(1, ResetReason::Pin, 10) == 2);
	CHECK(update_short_resets(4, ResetReason::Pin, 5) == 5);
	CHECK(update_short_resets(3, ResetReason::Pin, 1) == 0);    // too quick (bootloader gesture)
	CHECK(update_short_resets(3, ResetReason::Pin, 0) == 0);
	CHECK(update_short_resets(3, ResetReason::Pin, 11) == 0);   // a boot that lived longer
	CHECK(update_short_resets(3, ResetReason::Watchdog, 5) == 0);
	CHECK(update_short_resets(3, ResetReason::Software, 5) == 0);
	CHECK(update_short_resets(3, ResetReason::Fault, 5) == 0);
	CHECK(update_short_resets(3, ResetReason::PowerOn, 5) == 0);
	CHECK(update_short_resets(250, ResetReason::Pin, 5) == 250);  // saturates
}

TEST_CASE("slow resets: five slow presses in a row count to five, a long boot clears")
{
	Retained r = fresh();
	std::uint8_t count = 0;
	for (int press = 1; press <= 5; ++press) {
		r.uptime_s = 4;  // the previous boot lived 4 s
		retained_seal(r);
		count = retained_on_boot(r, kCausePin).short_resets;
		CHECK(count == press);
	}
	r.uptime_s = 60;
	retained_seal(r);
	CHECK(retained_on_boot(r, kCausePin).short_resets == 0);
	CHECK(r.short_resets == 0);
}

TEST_CASE("slow resets: the counter survives between boots through the record")
{
	Retained r = fresh();
	r.uptime_s = 3;
	retained_seal(r);
	retained_on_boot(r, kCausePin);
	CHECK(r.short_resets == 1);
	CHECK(retained_valid(r));
	r.uptime_s = 6;
	retained_seal(r);
	CHECK(retained_on_boot(r, kCausePin).short_resets == 2);
}
