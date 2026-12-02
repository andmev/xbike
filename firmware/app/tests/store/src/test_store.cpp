// L2: the store adapter against Zephyr settings (NVS) on the flash simulator (FW2.7; catalogue S4,
// S6, S9, E6/E7 persistence side). A "reboot" re-mounts NVS from the flash content and rebuilds every
// RAM structure; corruption is injected both through settings (wrong length, wrong CRC) and as bit
// flips straight into the simulated flash.
#include <zephyr/ztest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>

#include <xbike/app_core.h>
#include <xbike/home_level_map.h>

#include "adapters/store/settings_store.h"
#include "fixture.h"

using namespace xbike;
using namespace xbike::app;
using namespace xbike::app::store;
using fixture::record;

namespace {

SettingsStore g_store;

// A fresh boot: new adapter object, settings mounted again from flash.
StoredState boot()
{
	g_store.~SettingsStore();
	new (&g_store) SettingsStore();
	fixture::reboot_settings();
	return g_store.load();
}

CrashData baseline_crash()
{
	CrashData c;
	c.count = 2;
	c.uptimes[0] = 11;
	c.uptimes[1] = 222;
	return c;
}

void write_baseline(unsigned records)
{
	g_store.persist_level(PersistLevel{9});
	PersistCrashLoop c{};
	c.count = 2;
	c.uptimes[0] = 11;
	c.uptimes[1] = 222;
	g_store.persist_crash_loop(c);
	for (unsigned i = 0; i < records; ++i) {
		g_store.journal_persist(JournalPersist{record(i)});
	}
}

void expect_journal(const StoredState &st, std::uint32_t first, std::size_t count)
{
	Journal j;
	if (count == 0) {
		zassert_equal(st.journal_len, 0u, "no journal expected");
		return;
	}
	zassert_not_null(st.journal_bytes);
	zassert_true(j.deserialize(st.journal_bytes, st.journal_len), "core accepts the bytes");
	zassert_equal(j.size(), count, "record count");
	for (std::size_t i = 0; i < count; ++i) {
		const JournalRecord got = j.at(i);
		const JournalRecord want = record(first + static_cast<std::uint32_t>(i));
		zassert_equal(got.uptime_s, want.uptime_s, "record %u", (unsigned)i);
		zassert_equal(got.type, want.type);
		zassert_equal(got.arg8, want.arg8);
		zassert_equal(got.arg16, want.arg16);
	}
}

void expect_crash(const StoredState &st, bool present)
{
	zassert_equal(st.crash_count, present ? 2 : 0);
	zassert_equal(st.crash_uptimes[0], present ? 11u : 0u);
	zassert_equal(st.crash_uptimes[1], present ? 222u : 0u);
}

void put(const char *key, const std::uint8_t *v, std::size_t len)
{
	zassert_equal(settings_save_one(key, v, len), 0, "put %s", key);
}

void before(void *)
{
	fixture::wipe();
	g_store.~SettingsStore();
	new (&g_store) SettingsStore();
	fixture::reboot_settings();
}

} // namespace

ZTEST_SUITE(store, NULL, NULL, before, NULL, NULL);

// ---- the byte formats ------------------------------------------------------------------------

ZTEST(store, test_crc16_check_value)
{
	const std::uint8_t s[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
	zassert_equal(crc16(s, sizeof s), 0x29B1, "CRC-16/CCITT-FALSE check value");
}

ZTEST(store, test_codec_round_trip_and_rejects)
{
	std::uint8_t b[kMaxValue];
	std::uint8_t v = 0;
	zassert_true(decode_version(b, encode_version(1, b), v));
	zassert_equal(v, 1);
	std::uint8_t lvl = 0;
	zassert_true(decode_level(b, encode_level(12, b), lvl));
	zassert_equal(lvl, 12);
	zassert_false(decode_level(b, encode_level(0, b), lvl), "level 0 is not a stored level");
	zassert_false(decode_level(b, encode_level(kMaxStoredLevel + 1, b), lvl));
	CrashData c;
	zassert_false(decode_crash(b, encode_version(1, b), c), "wrong length");
	const std::size_t n = encode_crash(baseline_crash(), b);
	zassert_true(decode_crash(b, n, c));
	zassert_equal(c.count, 2);
	b[0] = 6;  // count above 5: fails the CRC first, and the range check would catch a re-sealed one
	zassert_false(decode_crash(b, n, c));
	JournalPage p;
	p.base_seq = 16;
	p.n = 3;
	for (int i = 0; i < 3; ++i) {
		p.rec[i] = record(i);
	}
	const std::size_t pn = encode_page(p, b);
	JournalPage q;
	zassert_true(decode_page(b, pn, q));
	zassert_equal(q.base_seq, 16u);
	zassert_equal(q.n, 3);
	zassert_equal(q.rec[2].arg16, p.rec[2].arg16);
	p.base_seq = 12;  // not a multiple of 8
	zassert_false(decode_page(b, encode_page(p, b), q));
	p.base_seq = 8;
	p.rec[1].type = 0;  // an empty slot inside a page
	zassert_false(decode_page(b, encode_page(p, b), q));
	zassert_equal(parse_page_name("j/7"), 7);
	zassert_equal(parse_page_name("j/8"), -1);
	zassert_equal(parse_page_name("j/07"), -1);
	zassert_equal(parse_page_name("lvl"), -1);
}

// ---- save -> reboot -> load ------------------------------------------------------------------

ZTEST(store, test_first_boot_gives_defaults_without_flags)
{
	const StoredState s = boot();
	zassert_equal(s.level, 0);
	zassert_equal(s.crash_count, 0);
	zassert_equal(s.journal_len, 0u);
	zassert_equal(s.flags, 0);
}

ZTEST(store, test_every_key_survives_a_reboot)
{
	boot();
	write_baseline(20);  // 3 pages: 8 + 8 + 4
	const StoredState s = boot();
	zassert_equal(s.flags, 0, "clean data raises no flag");
	zassert_equal(s.level, 9);
	expect_crash(s, true);
	expect_journal(s, 0, 20);
	zassert_equal(g_store.stats().writes_dropped, 0u);
}

ZTEST(store, test_level_zero_erases_the_stored_level)
{
	boot();
	write_baseline(0);
	g_store.persist_level(PersistLevel{0});
	const StoredState s = boot();
	zassert_equal(s.level, 0);
	zassert_equal(s.flags, 0);
	expect_crash(s, true);
}

ZTEST(store, test_latest_level_wins)
{
	boot();
	for (std::uint8_t l = 1; l <= 16; ++l) {
		g_store.persist_level(PersistLevel{l});
	}
	zassert_equal(boot().level, 16);
}

ZTEST(store, test_journal_64_records_round_trip)
{
	boot();
	for (unsigned i = 0; i < 64; ++i) {
		g_store.journal_persist(JournalPersist{record(i)});
	}
	const StoredState s = boot();
	zassert_equal(s.flags, 0);
	expect_journal(s, 0, 64);
	zassert_equal(s.journal_len, kJournalHeaderSize + 64 * kJournalRecordSize);
}

// Flash keeps whole pages of 8 records: after T >= 64 records it holds the newest 56 + (T-1) % 8 + 1,
// i.e. between 57 and 64 (the RAM ring of the core holds all 64).
static void expect_newest(const StoredState &st, std::uint32_t total)
{
	const std::uint32_t last_page = total % 8 == 0 ? 8 : total % 8;
	const std::uint32_t count = 56 + last_page;
	expect_journal(st, total - count, count);
}

ZTEST(store, test_journal_wraps_and_keeps_the_newest_pages_across_reboots)
{
	boot();
	for (unsigned i = 0; i < 100; ++i) {
		g_store.journal_persist(JournalPersist{record(i)});
	}
	StoredState s = boot();
	zassert_equal(s.flags, 0);
	expect_newest(s, 100);
	// Appending after a reboot continues the sequence in the same pages.
	for (unsigned i = 100; i < 113; ++i) {
		g_store.journal_persist(JournalPersist{record(i)});
	}
	s = boot();
	zassert_equal(s.flags, 0);
	expect_newest(s, 113);
	// A page that holds a single record survives a reboot too.
	g_store.journal_persist(JournalPersist{record(113)});
	expect_newest(boot(), 114);
}

// ---- corruption (S4): defaults and a flag, never a crash -------------------------------------

namespace {
struct Victim {
	const char *key;
	const char *name;
};
} // namespace

ZTEST(store, test_corrupt_level_value_gives_defaults_for_it_only)
{
	std::uint8_t bad[4];
	for (int variant = 0; variant < 4; ++variant) {
		before(nullptr);
		boot();
		write_baseline(20);
		std::size_t len = encode_level(9, bad);
		switch (variant) {
		case 0:
			len -= 1;  // truncated
			break;
		case 1:
			bad[len++] = 0;  // one byte too long
			break;
		case 2:
			bad[1] ^= 0x40;  // wrong CRC
			break;
		case 3:
			bad[0] = 200;  // out of range (re-sealed so only the range check can catch it)
			len = encode_level(200, bad);
			break;
		}
		put(kKeyLevel, bad, len);
		const StoredState s = boot();
		zassert_equal(s.level, 0, "variant %d", variant);
		zassert_true(s.flags & kStoreCorrupt, "variant %d", variant);
		zassert_false(s.flags & (kStoreSchemaMismatch | kStoreMountFailed));
		expect_crash(s, true);
		expect_journal(s, 0, 20);
	}
}

ZTEST(store, test_corrupt_crash_value_gives_defaults_for_it_only)
{
	std::uint8_t bad[kMaxValue];
	for (int variant = 0; variant < 4; ++variant) {
		before(nullptr);
		boot();
		write_baseline(20);
		std::size_t len = encode_crash(baseline_crash(), bad);
		switch (variant) {
		case 0:
			len -= 1;
			break;
		case 1:
			bad[len++] = 0;  // one byte too long
			break;
		case 2:
			bad[5] ^= 0x01;  // payload bit flip, CRC now wrong
			break;
		case 3: {
			CrashData c = baseline_crash();
			c.count = 9;  // re-sealed but out of range
			std::uint8_t tmp[kMaxValue];
			std::size_t n = encode_crash(c, tmp);
			std::memcpy(bad, tmp, n);
			len = n;
			break;
		}
		}
		put(kKeyCrash, bad, len);
		const StoredState s = boot();
		zassert_equal(s.level, 9, "variant %d", variant);
		zassert_equal(s.crash_count, 0, "variant %d", variant);
		zassert_true(s.flags & kStoreCorrupt, "variant %d", variant);
		expect_journal(s, 0, 20);
	}
}

ZTEST(store, test_corrupt_journal_page_loses_that_page_only)
{
	std::uint8_t bad[kMaxValue];
	for (int variant = 0; variant < 4; ++variant) {
		before(nullptr);
		boot();
		write_baseline(20);  // page 0: records 0-7, page 1: 8-15, page 2: 16-19
		JournalPage p;
		p.base_seq = 8;
		p.n = 8;
		for (unsigned i = 0; i < 8; ++i) {
			p.rec[i] = record(8 + i);
		}
		std::size_t len = encode_page(p, bad);
		switch (variant) {
		case 0:
			len -= 3;
			break;
		case 1:
			bad[10] ^= 0x80;
			break;
		case 2: {
			JournalPage q = p;  // page 1 must hold base_seq 8..15 (mod 64): this one belongs to page 3
			q.base_seq = 24;
			len = encode_page(q, bad);
			break;
		}
		case 3:
			std::memset(bad, 0xAA, len);
			break;
		}
		put("xbike/j/1", bad, len);
		const StoredState s = boot();
		zassert_equal(s.level, 9);
		expect_crash(s, true);
		zassert_true(s.flags & kStoreCorrupt, "variant %d", variant);
		// Pages 0 and 2 are still there: 8 + 4 records, in order.
		Journal j;
		zassert_true(j.deserialize(s.journal_bytes, s.journal_len));
		zassert_equal(j.size(), 12u, "variant %d", variant);
		zassert_equal(j.at(0).arg8, record(0).arg8);
		zassert_equal(j.at(7).arg8, record(7).arg8);
		zassert_equal(j.at(8).arg8, record(16).arg8);
		zassert_equal(j.at(11).arg8, record(19).arg8);
	}
}

ZTEST(store, test_bit_flips_in_flash_are_caught_by_the_crc)
{
	boot();
	write_baseline(20);
	std::uint8_t enc[kMaxValue];
	const std::size_t n = encode_crash(baseline_crash(), enc);
	const long at = fixture::find(enc, n);
	zassert_true(at >= 0, "the crash value is in the partition");
	fixture::partition()[at + 7] ^= 0x10;  // inside the payload; NVS itself does not check data
	const StoredState s = boot();
	zassert_equal(s.crash_count, 0);
	zassert_true(s.flags & kStoreCorrupt);
	zassert_equal(s.level, 9);
	expect_journal(s, 0, 20);
}

ZTEST(store, test_unreadable_version_means_defaults_and_a_flag)
{
	boot();
	write_baseline(20);
	std::uint8_t v[3];
	std::size_t n = encode_version(kSchemaVersion, v);
	v[2] ^= 0xFF;
	put(kKeyVersion, v, n);
	const StoredState s = boot();
	zassert_equal(s.level, 0);
	zassert_equal(s.crash_count, 0);
	zassert_equal(s.journal_len, 0u);
	zassert_true(s.flags & kStoreCorrupt);
}

ZTEST(store, test_other_schema_version_means_defaults_and_a_flag)
{
	for (std::uint8_t other : {std::uint8_t{0}, std::uint8_t{2}, std::uint8_t{99}}) {
		before(nullptr);
		boot();
		write_baseline(20);
		std::uint8_t v[3];
		put(kKeyVersion, v, encode_version(other, v));
		const StoredState s = boot();
		zassert_equal(s.level, 0, "version %u", other);
		zassert_equal(s.crash_count, 0);
		zassert_equal(s.journal_len, 0u);
		zassert_true(s.flags & kStoreSchemaMismatch);
		zassert_false(s.flags & kStoreCorrupt);
	}
}

ZTEST(store, test_first_write_after_a_version_change_cleans_only_our_keys)
{
	boot();
	write_baseline(20);
	// A foreign key, like Matter's: it must survive everything below.
	const std::uint8_t foreign[] = {1, 2, 3, 4, 5};
	put("ch/fabric0", foreign, sizeof foreign);
	std::uint8_t v[3];
	put(kKeyVersion, v, encode_version(2, v));

	StoredState s = boot();
	zassert_true(s.flags & kStoreSchemaMismatch);
	g_store.persist_level(PersistLevel{5});  // the first write: stale keys go, version is rewritten

	s = boot();
	zassert_equal(s.flags, 0, "now a clean current-version partition");
	zassert_equal(s.level, 5);
	zassert_equal(s.crash_count, 0, "the stale crash key was deleted, not reinterpreted");
	zassert_equal(s.journal_len, 0u);
	std::uint8_t buf[8] = {};
	zassert_equal(settings_load_one("ch/fabric0", buf, sizeof buf), (ssize_t)sizeof foreign);
	zassert_equal(std::memcmp(buf, foreign, sizeof foreign), 0, "foreign data untouched");
}

ZTEST(store, test_unknown_keys_under_our_subtree_are_ignored_and_kept)
{
	boot();
	write_baseline(3);
	const std::uint8_t x[] = {7};
	put("xbike/future", x, 1);  // a key a newer firmware added without a version bump
	const StoredState s = boot();
	zassert_equal(s.flags, 0);
	zassert_equal(s.level, 9);
	std::uint8_t b[1];
	zassert_equal(settings_load_one("xbike/future", b, 1), 1);
}

// ---- a full partition (S4) -------------------------------------------------------------------

ZTEST(store, test_full_partition_drops_writes_counts_them_and_still_reads)
{
	boot();
	write_baseline(20);
	// Another user (Matter later) fills everything that is left.
	std::uint8_t blob[200];
	std::memset(blob, 0x5A, sizeof blob);
	int filled = 0;
	for (; filled < 1000; ++filled) {
		char name[16];
		std::snprintf(name, sizeof name, "fill/%03d", filled);
		if (settings_save_one(name, blob, sizeof blob) != 0) {
			break;
		}
	}
	zassert_true(filled > 10 && filled < 1000, "the partition filled up (%d keys)", filled);

	const std::uint32_t dropped_before = g_store.stats().writes_dropped;
	for (unsigned i = 20; i < 64; ++i) {
		g_store.journal_persist(JournalPersist{record(i)});  // needs new pages: no room
	}
	zassert_true(g_store.stats().writes_dropped > dropped_before, "writes were dropped and counted");

	// Nothing throws, and what was stored before is still readable after a reboot.
	const StoredState s = boot();
	zassert_false(s.flags & kStoreMountFailed);
	zassert_equal(s.level, 9);
	expect_crash(s, true);
	Journal j;
	zassert_true(j.deserialize(s.journal_bytes, s.journal_len));
	zassert_true(j.size() >= 16, "the full pages written before are intact");
	for (std::size_t i = 0; i < 16; ++i) {
		zassert_equal(j.at(i).arg8, record(static_cast<std::uint32_t>(i)).arg8);
	}
	// The device keeps running: persisting again does not crash either.
	g_store.persist_level(PersistLevel{3});
	g_store.persist_crash_loop(PersistCrashLoop{});
}

// ---- wear (S9): 1000 level changes through the real core ------------------------------------

namespace {
constexpr std::uint64_t kSec = kTicksPerSecond;

struct Executor {
	SettingsStore &store;
	unsigned level_cmds = 0, crash_cmds = 0, journal_cmds = 0;
	std::uint64_t last_level_at = 0;
	std::uint64_t min_level_gap = UINT64_MAX;
	std::size_t est_bytes = 0;
	std::uint8_t last_level = 0;

	static std::size_t align4(std::size_t n) { return (n + 3) & ~std::size_t{3}; }
	// Bytes one NVS write of `len` data bytes occupies: data aligned to the 4-byte write block, plus
	// one 8-byte allocation table entry.
	static std::size_t cost(std::size_t len) { return align4(len) + 8; }

	void run(const Event &e, CommandQueue &q, AppCore &core)
	{
		q.clear();
		core.handle(e, q);
		for (std::size_t i = 0; i < q.size(); ++i) {
			const Command &c = q[i];
			switch (c.type) {
			case CommandType::PersistLevel:
				if (level_cmds > 0) {
					min_level_gap = std::min(min_level_gap, e.ticks - last_level_at);
				}
				last_level_at = e.ticks;
				++level_cmds;
				last_level = c.persist_level.level;
				est_bytes += cost(kLevelPayload + kCrcSize);
				store.persist_level(c.persist_level);
				break;
			case CommandType::PersistCrashLoop:
				++crash_cmds;
				est_bytes += cost(kCrashPayload + kCrcSize);
				store.persist_crash_loop(c.persist_crash_loop);
				break;
			case CommandType::JournalPersist:
				est_bytes += cost(5 + kJournalRecordSize * ((journal_cmds % kRecordsPerPage) + 1) + kCrcSize);
				++journal_cmds;
				store.journal_persist(c.journal_persist);
				break;
			default:
				break;
			}
		}
	}
};
} // namespace

ZTEST(store, test_1000_level_changes_at_the_core_rate_limit_wear_estimate)
{
	boot();
	static AppCore core;
	static CommandQueue q;
	Executor ex{g_store};

	Boot b{};
	b.reset_reason = ResetReason::PowerOn;
	b.battery_mv = 3900;
	b.pulses_per_rev = 1;
	b.matter_enabled = true;  // the Home path is how a level is set
	std::uint64_t t = 0;
	ex.run(Event::of(t, b), q, core);

	const fixture::SimCounters c0 = fixture::counters();
	constexpr unsigned kChanges = 1000;
	for (unsigned i = 0; i < kChanges; ++i) {
		// Start at 2: a fresh device is already at level 1 (the default since 2026-12-02), so 1 first would be no change.
		const std::uint8_t level = static_cast<std::uint8_t>(1 + (i + 1) % 16);  // always a new level
		t += 11 * kSec;
		HomeSetpointWritten w{};
		w.centi_degrees = setpoint_from_level(level);
		w.source = LevelSource::Home;
		ex.run(Event::of(t, w), q, core);
		t += 10 * kSec + kSec / 2;  // 10 s after the change the persist delay has passed
		ex.run(Event::of(t, Tick{}), q, core);
	}
	const fixture::SimCounters c1 = fixture::counters();
	const std::uint32_t erases = c1.erase_calls - c0.erase_calls;
	const std::uint32_t written = c1.bytes_written - c0.bytes_written;

	zassert_equal(ex.level_cmds, kChanges, "every change was persisted once");
	zassert_true(ex.min_level_gap >= 10 * kSec, "the core never writes the level faster than every 10 s");
	zassert_true(ex.journal_cmds <= 50, "journal budget: %u records in %u s", ex.journal_cmds,
		     (unsigned)(t / kSec));
	zassert_equal(g_store.stats().writes_dropped, 0u);
	zassert_equal(g_store.stats().writes_ok, ex.level_cmds + ex.crash_cmds + ex.journal_cmds + 1,
		      "one write per command plus the schema version");

	// Estimate: bytes the commands occupy / usable bytes per 4 kB sector, plus what garbage
	// collection copies. The simulator counts the real erases.
	const std::size_t usable = 4096 - 2 * 8;  // the sector-close and GC-done entries
	const std::uint32_t est_erases = static_cast<std::uint32_t>((ex.est_bytes + usable - 1) / usable);
	printk("store wear: %u level writes, %u journal records, %u crash writes\n", ex.level_cmds,
	       ex.journal_cmds, ex.crash_cmds);
	printk("store wear: estimate %u bytes -> %u erases; simulator: %u bytes written, %u erases\n",
	       (unsigned)ex.est_bytes, est_erases, written, erases);
	printk("store wear: per sector (8 sectors): %u erases for %u level changes; at the 10 s limit all day "
	       "(8640/day) that is %u erases/sector/year\n",
	       (erases + 7) / 8, kChanges, (unsigned)((uint64_t)erases * 8640 * 365 / kChanges / 8));
	zassert_true(erases + 1 >= est_erases, "no fewer erases than the estimate (%u vs %u)", erases, est_erases);
	zassert_true(erases <= est_erases + 2, "garbage collection adds at most two (%u vs %u)", erases,
		     est_erases);
	zassert_true(written >= ex.est_bytes && written < ex.est_bytes + ex.est_bytes / 4,
		     "bytes written %u vs estimate %u", written, (unsigned)ex.est_bytes);

	// And after a reboot the last level and the journal come back.
	const StoredState s = boot();
	zassert_equal(s.flags, 0);
	zassert_equal(s.level, ex.last_level);
	Journal j;
	zassert_true(j.deserialize(s.journal_bytes, s.journal_len));
	zassert_true(j.size() > 0 && j.size() <= 50);
}
