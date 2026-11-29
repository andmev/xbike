#include "diag_snapshot.h"

namespace xbike::app {

void DiagSnapshot::publish(const Journal &journal, std::uint32_t command_overflows)
{
	// Journal::append changes size() or, once the ring is full, dropped(): that is the change test.
	const bool journal_changed = !published_ || journal.size() != seen_size_ ||
				     journal.dropped() != seen_dropped_;
	if (!journal_changed && command_overflows == overflows_) {
		return;
	}
	k_spinlock_key_t key = k_spin_lock(&lock_);
	if (journal_changed) {
		snap_ = journal;
	}
	overflows_ = command_overflows;
	k_spin_unlock(&lock_, key);
	published_ = true;
	seen_size_ = journal.size();
	seen_dropped_ = journal.dropped();
}

void DiagSnapshot::set_reset_reason(std::uint8_t reason)
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	reset_reason_ = reason;
	k_spin_unlock(&lock_, key);
}

ble::DiagnosticsInfo DiagSnapshot::info() const
{
	ble::DiagnosticsInfo i;
	k_spinlock_key_t key = k_spin_lock(&lock_);
	i.reset_reason = reset_reason_;
	i.command_overflows = overflows_;
	i.journal_dropped = snap_.dropped();
	k_spin_unlock(&lock_, key);
	return i;
}

std::size_t DiagSnapshot::journal(std::uint8_t *out, std::size_t len) const
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	const std::size_t n = snap_.serialize(out, len);
	k_spin_unlock(&lock_, key);
	return n;
}

DiagSnapshot &diag_snapshot()
{
	static DiagSnapshot instance;
	return instance;
}

void diag_snapshot_install(std::uint8_t reset_reason)
{
	diag_snapshot().set_reset_reason(reset_reason);
	ble::set_diagnostics_provider([]() { return diag_snapshot().info(); });
	ble::set_journal_provider(
		[](std::uint8_t *out, std::size_t len) { return diag_snapshot().journal(out, len); });
}

void diag_snapshot_publish(const AppCore &core, std::uint32_t command_overflows)
{
	diag_snapshot().publish(core.journal(), command_overflows);
}

} // namespace xbike::app
