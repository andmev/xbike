// Status record of the Diagnostics service: ble/diagnostics.h, docs/diagnostics.md.
#include <cstdint>

#include "diagnostics.h"
#include "third_party/doctest.h"

using namespace xbike::app::ble;

TEST_CASE("diagnostics: defaults say 'not available'")
{
	std::uint8_t out[kStatusSize];
	encode_status(DiagnosticsStatus{}, out);
	CHECK(out[0] == 1);
	CHECK(out[1] == 0xFF);
	for (std::size_t i = 2; i < kStatusSize; ++i) {
		CHECK(out[i] == 0);
	}
}

TEST_CASE("diagnostics: byte layout v1, little-endian")
{
	DiagnosticsStatus s;
	s.info.reset_reason = 3;  // Watchdog
	s.info.command_overflows = 0x11223344;
	s.info.journal_dropped = 0x01020304;
	s.uptime_s = 0xA1B2C3D4;
	s.events_lost = 0x00000005;
	s.notify_skipped = 0x0000FF00;
	s.adv_start_failures = 0x7;
	s.notify_sent = 0xDEADBEEF;
	std::uint8_t out[kStatusSize];
	encode_status(s, out);
	const std::uint8_t expected[kStatusSize] = {
		0x01, 0x03, 0x00, 0x00,  // version, reset reason, reserved
		0xD4, 0xC3, 0xB2, 0xA1,  // uptime
		0x05, 0x00, 0x00, 0x00,  // events lost
		0x44, 0x33, 0x22, 0x11,  // command overflows
		0x04, 0x03, 0x02, 0x01,  // journal dropped
		0x00, 0xFF, 0x00, 0x00,  // notifications skipped
		0x07, 0x00, 0x00, 0x00,  // advertising start failures
		0xEF, 0xBE, 0xAD, 0xDE,  // notifications sent
	};
	for (std::size_t i = 0; i < kStatusSize; ++i) {
		CAPTURE(i);
		CHECK(out[i] == expected[i]);
	}
}

TEST_CASE("diagnostics: the journal read fits one ATT attribute")
{
	CHECK(kJournalMaxRead == 512);
	CHECK(kStatusSize <= kJournalMaxRead);
}
