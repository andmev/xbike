#pragma once
// Read-only Diagnostics service of the bridge (docs/firmware-architecture.md 5.7, docs/diagnostics.md).
//
// Three characteristics in a custom 128-bit service:
//   Status    fixed binary record: layout version, reset reason, uptime, counters (encode_status)
//   Firmware  the firmware version string (the same as Device Information 0x2A26)
//   Journal   Journal::serialize() bytes, at most kJournalMaxRead (one ATT attribute)
// The byte layouts are fixed per layout version and documented in docs/diagnostics.md; a change
// bumps kStatusLayoutVersion.
//
// Data the adapter cannot see itself (reset reason, command overflows, the journal) comes from
// the store/core through two provider callbacks. Until a package installs them the adapter
// reports "not available" (reset reason 0xFF, zero counters, an empty journal).
//
// Pure (no Zephyr includes): encode_status is unit-tested on the host.
#include <cstddef>
#include <cstdint>

namespace xbike::app::ble {

inline constexpr std::uint8_t kStatusLayoutVersion = 1;
inline constexpr std::size_t kStatusSize = 32;
inline constexpr std::uint8_t kResetReasonUnavailable = 0xFF;
// Largest attribute value ATT allows (BT_ATT_MAX_ATTRIBUTE_LEN): header + 63 journal records.
inline constexpr std::size_t kJournalMaxRead = 512;

// What a provider supplies (the store/core side).
struct DiagnosticsInfo {
	std::uint8_t reset_reason = kResetReasonUnavailable;  // xbike::ResetReason value
	std::uint32_t command_overflows = 0;                  // AppThread::command_overflows()
	std::uint32_t journal_dropped = 0;                    // Journal::dropped()
};

// Everything in the Status characteristic.
struct DiagnosticsStatus {
	DiagnosticsInfo info;
	std::uint32_t uptime_s = 0;
	std::uint32_t events_lost = 0;          // EventQueue::lost()
	std::uint32_t notify_skipped = 0;       // B1: -ENOTCONN / -ENOMEM / other, never retried
	std::uint32_t adv_start_failures = 0;   // B4
	std::uint32_t notify_sent = 0;
};

// Status record, little-endian:
//   0 u8 layout version (1)   1 u8 reset reason (0xFF = not available)   2 u16 reserved (0)
//   4 u32 uptime s   8 u32 events lost   12 u32 command overflows   16 u32 journal dropped
//   20 u32 notifications skipped   24 u32 advertising start failures   28 u32 notifications sent
void encode_status(const DiagnosticsStatus &s, std::uint8_t out[kStatusSize]);

// Called from the Bluetooth RX thread when a central reads the characteristic. Must not block
// and must return a consistent snapshot (the app thread may be changing the data meanwhile).
using DiagnosticsProvider = DiagnosticsInfo (*)();
// Writes at most `len` bytes of Journal::serialize() output into `out`; returns the count
// (0 = no journal available). Same threading rules as DiagnosticsProvider.
using JournalProvider = std::size_t (*)(std::uint8_t *out, std::size_t len);

// Install (or, with nullptr, remove) the providers. Any thread; takes effect on the next read.
void set_diagnostics_provider(DiagnosticsProvider provider);
void set_journal_provider(JournalProvider provider);

} // namespace xbike::app::ble
