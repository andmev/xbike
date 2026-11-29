#pragma once
// Adapter `store`: persistent settings in the `storage` partition (0xEC000, 32 kB): stored level,
// CrashLoop history, journal (docs/firmware-architecture.md 3.2, 5.3, 5.7, S4). Package FW2.7.
//
// Posts: nothing.
// Executes (always called on the app thread):
//   PersistLevel -> persist_level, PersistCrashLoop -> persist_crash_loop,
//   JournalPersist -> journal_persist
// load() runs once in main() before the Boot event, before the app thread exists.
// Threading: methods run on the app thread (or main before it starts) and may block for a flash
//   write. The core already rate-limits writes and forbids them below 3.40 V (erratum 242).
// Errors: a read error or corrupt data yields defaults (S4), never a crash.
#include <cstddef>
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app {

// What the Boot event needs from flash. Defaults = a first boot.
struct StoredState {
	std::uint8_t level = 0;  // 0 = none stored
	std::uint32_t crash_uptimes[CrashLoop::kResets] = {};
	std::uint8_t crash_count = 0;
	std::uint32_t journal_suppressed = 0;
	// Journal::serialize bytes. Must stay valid until the Boot event has been handled.
	const std::uint8_t *journal_bytes = nullptr;
	std::size_t journal_len = 0;
};

class Store {
 public:
	// Mounts settings and reads everything. Never fails: on error returns defaults.
	virtual StoredState load() = 0;

	virtual void persist_level(const PersistLevel &c) = 0;
	virtual void persist_crash_loop(const PersistCrashLoop &c) = 0;
	virtual void journal_persist(const JournalPersist &c) = 0;

 protected:
	~Store() = default;
};

// The implementation linked into this build (null stub until FW2.7).
Store &store_adapter();

} // namespace xbike::app
