// L2: the diagnostics snapshot (FW2.7): what the Bluetooth providers return is a consistent copy that
// the app thread published, never the live journal.
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <xbike/journal.h>

#include "adapters/store/diag_snapshot.h"
#include "main_fakes.h"

using namespace xbike;
using namespace xbike::app;

namespace {

Journal g_live;  // plays the core's journal

void add(std::uint32_t i)
{
	g_live.append(JournalType::LevelSet, static_cast<std::uint8_t>(i), static_cast<std::uint16_t>(i),
		      static_cast<std::uint64_t>(i) * kTicksPerSecond);
}

void before(void *)
{
	g_live.clear();
	diag_snapshot_install(ble::kResetReasonUnavailable);
	diag_snapshot().publish(g_live, 0);
}

std::size_t read_journal(std::uint8_t *out, std::size_t len)
{
	zassert_not_null(fakes::g_journal, "provider installed");
	return fakes::g_journal(out, len);
}

} // namespace

ZTEST_SUITE(diag, NULL, NULL, before, NULL, NULL);

ZTEST(diag, test_install_wires_both_providers_with_the_reset_reason)
{
	diag_snapshot_install(static_cast<std::uint8_t>(ResetReason::Watchdog));
	zassert_not_null(fakes::g_info);
	zassert_not_null(fakes::g_journal);
	const ble::DiagnosticsInfo i = fakes::g_info();
	zassert_equal(i.reset_reason, static_cast<std::uint8_t>(ResetReason::Watchdog));
	zassert_equal(i.command_overflows, 0u);
	zassert_equal(i.journal_dropped, 0u);
}

ZTEST(diag, test_counters_and_dropped_follow_the_published_state)
{
	for (std::uint32_t i = 0; i < 70; ++i) {
		add(i);  // 64 fit, 6 overwrite the oldest
	}
	diag_snapshot().publish(g_live, 4);
	const ble::DiagnosticsInfo i = fakes::g_info();
	zassert_equal(i.journal_dropped, 6u);
	zassert_equal(i.command_overflows, 4u);
}

ZTEST(diag, test_journal_provider_returns_the_serialised_core_journal)
{
	for (std::uint32_t i = 0; i < 10; ++i) {
		add(i);
	}
	diag_snapshot().publish(g_live, 0);
	std::uint8_t buf[ble::kJournalMaxRead];
	const std::size_t n = read_journal(buf, sizeof buf);
	zassert_equal(n, kJournalHeaderSize + 10 * kJournalRecordSize);
	Journal j;
	zassert_true(j.deserialize(buf, n));
	zassert_equal(j.size(), 10u);
	zassert_equal(j.at(9).arg8, 9);
}

ZTEST(diag, test_a_full_journal_is_cut_to_the_newest_records_that_fit_one_attribute)
{
	for (std::uint32_t i = 0; i < 64; ++i) {
		add(i);
	}
	diag_snapshot().publish(g_live, 0);
	std::uint8_t buf[ble::kJournalMaxRead];
	const std::size_t n = read_journal(buf, sizeof buf);
	zassert_equal(n, kJournalHeaderSize + 63 * kJournalRecordSize);
	Journal j;
	zassert_true(j.deserialize(buf, n));
	zassert_equal(j.size(), 63u);
	zassert_equal(j.at(0).arg8, 1, "the oldest record is the one left out");
	zassert_equal(j.at(62).arg8, 63);
}

ZTEST(diag, test_readers_see_the_published_copy_not_the_live_journal)
{
	add(1);
	diag_snapshot().publish(g_live, 0);
	add(2);  // live journal moves on, nothing published yet
	std::uint8_t buf[ble::kJournalMaxRead];
	Journal j;
	zassert_true(j.deserialize(buf, read_journal(buf, sizeof buf)));
	zassert_equal(j.size(), 1u);
	diag_snapshot().publish(g_live, 0);
	zassert_true(j.deserialize(buf, read_journal(buf, sizeof buf)));
	zassert_equal(j.size(), 2u);
}

namespace {
K_THREAD_STACK_DEFINE(reader_stack, 2048);
struct k_thread reader_thread;
atomic_t reader_stop;
atomic_t reader_bad;
atomic_t reader_reads;

void reader(void *, void *, void *)
{
	std::uint8_t buf[ble::kJournalMaxRead];
	while (!atomic_get(&reader_stop)) {
		const std::size_t n = fakes::g_journal(buf, sizeof buf);
		Journal j;
		bool ok = j.deserialize(buf, n);
		for (std::size_t i = 1; ok && i < j.size(); ++i) {
			ok = j.at(i).arg16 == static_cast<std::uint16_t>(j.at(i - 1).arg16 + 1);  // consecutive
		}
		if (!ok) {
			atomic_inc(&reader_bad);
		}
		atomic_inc(&reader_reads);
		k_msleep(1);
	}
}
} // namespace

ZTEST(diag, test_a_reader_thread_always_gets_a_consistent_journal)
{
	atomic_clear(&reader_stop);
	atomic_clear(&reader_bad);
	atomic_clear(&reader_reads);
	k_thread_create(&reader_thread, reader_stack, K_THREAD_STACK_SIZEOF(reader_stack), reader, nullptr,
			nullptr, nullptr, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	for (std::uint32_t i = 0; i < 300; ++i) {
		add(i);
		diag_snapshot().publish(g_live, i);
		k_msleep(1);
	}
	atomic_set(&reader_stop, 1);
	k_thread_join(&reader_thread, K_SECONDS(2));
	zassert_true(atomic_get(&reader_reads) > 10, "the reader ran");
	zassert_equal(atomic_get(&reader_bad), 0, "every read was a consistent snapshot");
}
