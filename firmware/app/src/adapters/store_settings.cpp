// `store` adapter on Zephyr settings (NVS backend) over the storage partition (FW2.7).
// Design, wear estimate and timing: docs/firmware-architecture.md 3.2, 5.3, 5.7, 6 and the block
// comment below. Contract: store.h. Formats: store/store_codec.h. Replaces store_null.cpp.
//
// Backend: NVS. The NCS (3.4.2) documents NVS as the settings backend for nRF52/nRF53 (ZMS is for
// the RRAM/MRAM nRF54 parts), its Matter stack on this chip uses the same Zephyr settings over the
// same `storage_partition`, and Zephyr's Kconfig picks NVS when it is enabled. So settings_save_one
// and the "xbike/" subtree can share the partition with Matter's keys without any migration later.
//
// Journal: one record per JournalPersist, kept in pages of 8 records (key xbike/j/0..7, a page is
// rewritten as it fills), so flash holds the newest 57..64 records (the core's RAM ring holds 64).
// One key per record would need 64 names (a settings write scans names) and ~3 kB of live data; one
// key for the whole journal would rewrite 520 B per record (~10x the wear).
//
// Wear (4 kB NVS sectors, 8 of them in 32 kB; write block 4 bytes, allocation entry 8 bytes):
//   level   value 3 bytes -> 4 B data + 8 B ATE = 12 B per write
//   journal one page of n records (7 + 8n B, 4-aligned) + 8 B ATE: average ~52 B per record
//   crash   27 -> 28 B + 8 = 36 B, only after an abnormal reset
//   Realistic day: 50 journal records + 20 level writes ~ 2.9 kB -> 0.7 sector erases per day, spread
//   over 8 sectors: ~32 erases per sector per year against 10 000 cycles. The pathological bound the
//   core allows (level changed every 10 s all day) is ~104 kB/day -> ~1200 erases/sector/year.
// The tests measure this with the flash simulator.
//
// Blocking: all writes run on the app thread. With the SoftDevice Controller every flash write and
// erase is a Multiprotocol Service Layer timeslot (nrf/drivers/mpsl/flash_sync): a write is 2 flash
// operations (data, ATE), a new key up to 6; each waits for a gap between radio events (normal
// priority for 10 ms, then high). A page erase takes up to 89.7 ms (FLASH_PAGE_ERASE_MAX_TIME_US);
// with CONFIG_SOC_FLASH_NRF_PARTIAL_ERASE it is cut into 3 ms slices so that the CPU is free between
// them. So: an update ~2 operations, tens of ms at most while connected; the rare garbage collection
// (about once per 1-2 weeks) copies the live entries of one sector (a few dozen operations) and
// erases it: up to ~1 s of wall time, mostly waiting for radio gaps. Nothing in the app thread's
// work is time critical: reed timestamps come from the ISR (ReedEdge carries its own time), the
// event queue (32 deep) absorbs a second of events, notifications are cumulative (B1) and the
// watchdog is fed every <= 20 s. A hardware stall remains: without partial erase the CPU stalls for
// the erase (<= 89.7 ms) and an ISR can run that late; with partial erase <= ~3 ms. That is why partial
// erase is on. A work queue would not change either effect, only make state less consistent.
#include "store/settings_store.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

using namespace store;

namespace {
constexpr std::uint32_t kSlowWriteMs = 100;  // log writes slower than this
} // namespace

// What one pass over the "xbike" subtree found, before it is judged as a whole.
struct LoadContext {
	bool any_key = false;
	bool ver_valid = false;
	std::uint8_t ver = 0;
	bool bad = false;  // a value of this version failed validation
	bool level_valid = false;
	std::uint8_t level = 0;
	bool crash_valid = false;
	CrashData crash;
	bool page_valid[kJournalPages] = {};
	JournalPage pages[kJournalPages];
	bool page_seen[kJournalPages] = {};

	static int cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg, void *param)
	{
		auto *c = static_cast<LoadContext *>(param);
		c->any_key = true;
		std::uint8_t buf[kMaxValue];
		const bool fits = len <= sizeof buf;
		ssize_t n = fits ? read_cb(cb_arg, buf, sizeof buf) : -EINVAL;
		const std::size_t got = n > 0 ? static_cast<std::size_t>(n) : 0;
		if (std::strcmp(key, "ver") == 0) {
			c->ver_valid = fits && decode_version(buf, got, c->ver);
		} else if (std::strcmp(key, "lvl") == 0) {
			c->level_valid = fits && decode_level(buf, got, c->level);
			c->bad = c->bad || !c->level_valid;
		} else if (std::strcmp(key, "crash") == 0) {
			c->crash_valid = fits && decode_crash(buf, got, c->crash);
			c->bad = c->bad || !c->crash_valid;
		} else {
			const int p = parse_page_name(key);
			if (p >= 0) {
				c->page_seen[p] = true;
				JournalPage pg;
				if (fits && decode_page(buf, got, pg) && (pg.base_seq / kRecordsPerPage) % kJournalPages ==
										 static_cast<std::uint32_t>(p)) {
					c->pages[p] = pg;
					c->page_valid[p] = true;
				} else {
					c->bad = true;
				}
			}
			// Any other key under xbike/ belongs to a newer firmware: ignored, kept.
		}
		return 0;
	}
};

StoredState SettingsStore::load()
{
	StoredState s;
	mounted_ = false;
	version_ok_ = false;
	stale_keys_ = false;
	next_seq_ = 0;
	for (auto &p : pages_) {
		p = JournalPage{};
	}

	const int rc = settings_subsys_init();
	if (rc != 0) {
		LOG_ERR("store: settings init failed (%d): running without persistence", rc);
		s.flags |= kStoreMountFailed;
		return s;
	}
	mounted_ = true;

	static LoadContext ctx;  // ~0.9 kB, kept off the main thread's stack
	ctx = LoadContext{};
	const int lrc = settings_load_subtree_direct(kSubtree, LoadContext::cb, &ctx);
	if (lrc != 0) {
		LOG_WRN("store: reading the xbike keys failed (%d)", lrc);
		s.flags |= kStoreCorrupt;
	}

	if (ctx.ver_valid && ctx.ver == kSchemaVersion) {
		version_ok_ = true;
	} else if (ctx.any_key) {
		// Keys of another version (or without a readable version): ignore all of them.
		stale_keys_ = true;
		s.flags |= (ctx.ver_valid ? kStoreSchemaMismatch : kStoreCorrupt);
		LOG_WRN("store: schema %s: using defaults", ctx.ver_valid ? "mismatch" : "version unreadable");
		return s;
	} else {
		return s;  // nothing stored: first boot
	}
	if (ctx.bad || lrc != 0) {
		s.flags |= kStoreCorrupt;
	}

	if (ctx.level_valid) {
		s.level = ctx.level;
	}
	if (ctx.crash_valid) {
		s.crash_count = ctx.crash.count;
		for (std::size_t i = 0; i < ctx.crash.count; ++i) {
			s.crash_uptimes[i] = ctx.crash.uptimes[i];
		}
	}

	// Journal: pages ordered by sequence number, oldest first, then the blob for Journal::deserialize.
	std::size_t order[kJournalPages];
	std::size_t n_pages = 0;
	for (std::size_t p = 0; p < kJournalPages; ++p) {
		if (ctx.page_valid[p]) {
			order[n_pages++] = p;
			pages_[p] = ctx.pages[p];
		}
	}
	for (std::size_t i = 1; i < n_pages; ++i) {  // insertion sort by base_seq: at most 8 pages
		const std::size_t v = order[i];
		std::size_t j = i;
		for (; j > 0 && ctx.pages[order[j - 1]].base_seq > ctx.pages[v].base_seq; --j) {
			order[j] = order[j - 1];
		}
		order[j] = v;
	}
	std::size_t count = 0;
	std::uint8_t *out = journal_blob_ + kJournalHeaderSize;
	for (std::size_t i = 0; i < n_pages; ++i) {
		const JournalPage &pg = ctx.pages[order[i]];
		for (std::size_t r = 0; r < pg.n && count < kJournalCapacity; ++r, ++count) {
			encode_record(pg.rec[r], out + count * kJournalRecordSize);
		}
	}
	if (n_pages > 0) {
		const JournalPage &last = ctx.pages[order[n_pages - 1]];
		next_seq_ = last.base_seq + last.n;
	}
	if (count > 0) {
		journal_blob_[0] = kJournalFormatVersion;
		journal_blob_[1] = static_cast<std::uint8_t>(count);
		journal_blob_[2] = 0;
		journal_blob_[3] = 0;
		s.journal_bytes = journal_blob_;
		s.journal_len = kJournalHeaderSize + count * kJournalRecordSize;
	}
	return s;
}

bool SettingsStore::write(const char *key, const std::uint8_t *value, std::size_t len)
{
	if (!mounted_) {
		stats_.writes_dropped++;
		return false;
	}
	const std::int64_t t0 = k_uptime_get();
	const int rc = settings_save_one(key, value, len);
	const std::uint32_t ms = static_cast<std::uint32_t>(k_uptime_get() - t0);
	stats_.max_write_ms = std::max(stats_.max_write_ms, ms);
	if (ms >= kSlowWriteMs) {
		LOG_WRN("store: write of %s took %u ms", key, ms);
	}
	if (rc != 0) {
		stats_.writes_dropped++;
		LOG_WRN("store: write of %s dropped (%d)", key, rc);
		return false;
	}
	stats_.writes_ok++;
	return true;
}

void SettingsStore::reset_own_keys()
{
	// Only our own keys: the partition itself (Matter pairing, Thread credentials) is never touched.
	settings_delete(kKeyVersion);
	settings_delete(kKeyLevel);
	settings_delete(kKeyCrash);
	char key[kPageKeySize];
	for (std::size_t p = 0; p < kJournalPages; ++p) {
		page_key(p, key);
		settings_delete(key);
	}
}

bool SettingsStore::ensure_version()
{
	if (!mounted_) {
		return false;
	}
	if (version_ok_) {
		return true;
	}
	if (stale_keys_) {
		reset_own_keys();
		stale_keys_ = false;
	}
	std::uint8_t v[kVersionPayload + kCrcSize];
	const std::size_t n = encode_version(kSchemaVersion, v);
	version_ok_ = write(kKeyVersion, v, n);
	return version_ok_;
}

void SettingsStore::persist_level(const PersistLevel &c)
{
	if (!ensure_version()) {
		stats_.writes_dropped++;
		return;
	}
	if (c.level == 0) {
		const int rc = settings_delete(kKeyLevel);
		if (rc != 0) {
			stats_.writes_dropped++;
		} else {
			stats_.writes_ok++;
		}
		return;
	}
	std::uint8_t v[kLevelPayload + kCrcSize];
	write(kKeyLevel, v, encode_level(c.level, v));
}

void SettingsStore::persist_crash_loop(const PersistCrashLoop &c)
{
	if (!ensure_version()) {
		stats_.writes_dropped++;
		return;
	}
	CrashData d;
	d.count = c.count > 5 ? 5 : c.count;
	for (std::size_t i = 0; i < d.count; ++i) {
		d.uptimes[i] = c.uptimes[i];
	}
	std::uint8_t v[kCrashPayload + kCrcSize];
	write(kKeyCrash, v, encode_crash(d, v));
}

void SettingsStore::journal_persist(const JournalPersist &c)
{
	// The RAM mirror advances even when the write is dropped: the next successful write of the page
	// carries the record too.
	const std::uint32_t seq = next_seq_++;
	const std::size_t page = (seq / kRecordsPerPage) % kJournalPages;
	const std::size_t pos = seq % kRecordsPerPage;
	JournalPage &pg = pages_[page];
	if (pos == 0) {
		pg = JournalPage{};
		pg.base_seq = seq;
	}
	pg.rec[pos] = c.record;
	pg.n = static_cast<std::uint8_t>(pos + 1);
	if (!ensure_version()) {
		stats_.writes_dropped++;
		return;
	}
	std::uint8_t v[kMaxValue];
	char key[kPageKeySize];
	page_key(page, key);
	write(key, v, encode_page(pg, v));
}

Store &store_adapter()
{
	static SettingsStore adapter;
	return adapter;
}

} // namespace xbike::app
