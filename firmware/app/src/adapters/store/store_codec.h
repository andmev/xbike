#pragma once
// Byte formats of the values the `store` adapter keeps in settings (FW2.7). Pure: no Zephyr includes.
//
// Every value is `payload || crc16`, little-endian, CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)
// over the payload. The settings backend already protects each flash record against torn writes,
// but not against a logical mistake (wrong length, a key left by another firmware): the CRC and the
// range checks below turn every such case into "defaults + flag", never a crash (S4).
//
// Keys (docs/firmware-architecture.md 5.3, 5.7; layout version kSchemaVersion):
//   xbike/ver    u8 schema version
//   xbike/lvl    u8 level (1..kMaxStoredLevel); the key is deleted when no level is stored
//   xbike/crash  u8 count (0..5), then 5 x u32 uptimes (unused entries 0)
//   xbike/j/N    journal page N (0..7): u32 base_seq (multiple of 8), u8 n (1..8), then n 8-byte records;
//                the record with sequence number s lives in page (s / 8) % 8 at position s % 8
#include <cstddef>
#include <cstdint>

#include <xbike/journal.h>

namespace xbike::app::store {

inline constexpr std::uint8_t kSchemaVersion = 1;
inline constexpr std::uint8_t kMaxStoredLevel = 32;  // sanity bound; AppCore validates the real range
inline constexpr std::size_t kCrcSize = 2;

inline constexpr std::size_t kLevelPayload = 1;
inline constexpr std::size_t kVersionPayload = 1;
inline constexpr std::size_t kCrashPayload = 1 + 4 * 5;
inline constexpr std::size_t kRecordsPerPage = 8;
inline constexpr std::size_t kJournalPages = kJournalCapacity / kRecordsPerPage;
inline constexpr std::size_t kPageMaxPayload = 4 + 1 + kRecordsPerPage * kJournalRecordSize;
// Largest value of all (a full journal page).
inline constexpr std::size_t kMaxValue = kPageMaxPayload + kCrcSize;

std::uint16_t crc16(const std::uint8_t *data, std::size_t len);

// Appends the CRC; returns the total length. `out` must hold payload_len + kCrcSize.
std::size_t seal(const std::uint8_t *payload, std::size_t payload_len, std::uint8_t *out);
// True when `len` == expected_payload + kCrcSize and the CRC matches. The payload starts at `in`.
bool check(const std::uint8_t *in, std::size_t len, std::size_t expected_payload);

struct CrashData {
	std::uint8_t count = 0;
	std::uint32_t uptimes[5] = {};
};

std::size_t encode_version(std::uint8_t v, std::uint8_t *out);
std::size_t encode_level(std::uint8_t level, std::uint8_t *out);
std::size_t encode_crash(const CrashData &c, std::uint8_t *out);
// One journal page: `n` (1..kRecordsPerPage) records starting at sequence number base_seq.
struct JournalPage {
	std::uint32_t base_seq = 0;
	std::uint8_t n = 0;
	JournalRecord rec[kRecordsPerPage] = {};
};
std::size_t encode_page(const JournalPage &p, std::uint8_t *out);

bool decode_version(const std::uint8_t *in, std::size_t len, std::uint8_t &v);
bool decode_level(const std::uint8_t *in, std::size_t len, std::uint8_t &level);
bool decode_crash(const std::uint8_t *in, std::size_t len, CrashData &c);
// Also checks the page invariants: base_seq % 8 == 0, 1 <= n <= 8, no record of type 0.
bool decode_page(const std::uint8_t *in, std::size_t len, JournalPage &p);

// Key names. `page_key` writes "xbike/j/N" (NUL-terminated, 10 bytes) for page < kJournalPages.
inline constexpr const char *kSubtree = "xbike";
inline constexpr const char *kKeyVersion = "xbike/ver";
inline constexpr const char *kKeyLevel = "xbike/lvl";
inline constexpr const char *kKeyCrash = "xbike/crash";
inline constexpr std::size_t kPageKeySize = 10;
void page_key(std::size_t page, char out[kPageKeySize]);
// Parses the part after "xbike/" ("ver", "lvl", "crash", "j/N"); returns the page or -1.
int parse_page_name(const char *name);

} // namespace xbike::app::store
