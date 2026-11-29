#pragma once
// The real `store` adapter (FW2.7): Zephyr settings (NVS backend) over the storage partition.
// Interface and contract: ../store.h. Key layout and byte formats: store_codec.h.
//
// Schema rule (S6): `xbike/ver` is the layout version of OUR keys. The partition is never erased.
//   stored == current   -> read everything.
//   stored != current   -> every xbike value is ignored (defaults + kStoreSchemaMismatch); the first
//                          write then deletes OUR stale keys (never anything else, Matter keeps its own
//                          keys) and writes the current version. A future version that changes a layout
//                          adds a migration here, reading the old layout, before bumping kSchemaVersion;
//                          adding a new key needs no bump.
// Write failures (partition full, flash error) drop the write and count it; reads keep working.
#include <cstddef>
#include <cstdint>

#include "../store.h"
#include "store_codec.h"

namespace xbike::app {

struct StoreStats {
	std::uint32_t writes_ok = 0;
	std::uint32_t writes_dropped = 0;  // failed settings write, or settings not mounted
	std::uint32_t max_write_ms = 0;    // longest single settings write seen (flash + radio sync)
};

class SettingsStore final : public Store {
 public:
	// Starts settings (idempotent: Matter may start it too) and reads all xbike keys. Callable again
	// to re-read (used by the tests to simulate a reboot after re-initialising settings).
	StoredState load() override;

	void persist_level(const PersistLevel &c) override;
	void persist_crash_loop(const PersistCrashLoop &c) override;
	void journal_persist(const JournalPersist &c) override;

	StoreStats stats() const { return stats_; }

 private:
	bool ensure_version();
	bool write(const char *key, const std::uint8_t *value, std::size_t len);
	void reset_own_keys();

	bool mounted_ = false;
	bool version_ok_ = false;  // `xbike/ver` in flash equals kSchemaVersion
	bool stale_keys_ = false;  // keys of another version are present: delete before the first write
	std::uint32_t next_seq_ = 0;
	store::JournalPage pages_[store::kJournalPages];  // RAM mirror of the journal pages
	std::uint8_t journal_blob_[kJournalHeaderSize + kJournalCapacity * kJournalRecordSize];
	StoreStats stats_;
};

} // namespace xbike::app
