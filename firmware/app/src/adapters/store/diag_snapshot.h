#pragma once
// Feeds the Diagnostics service (adapters/ble/diagnostics.h) with data owned by the app thread
// (FW2.7). The Bluetooth host calls the providers from its own RX thread while the app thread keeps
// changing the core's journal, so the app thread publishes a copy after every event that changed
// something, and the providers read that copy under a spinlock (a copy of ~0.5 kB: microseconds).
#include <zephyr/kernel.h>

#include <cstddef>
#include <cstdint>

#include <xbike/app_core.h>

#include "../ble/diagnostics.h"

namespace xbike::app {

class DiagSnapshot {
 public:
	// App thread (or before it starts). Cheap when nothing changed.
	void publish(const Journal &journal, std::uint32_t command_overflows);
	void set_reset_reason(std::uint8_t reason);

	// Any thread; these are what the BLE providers call.
	ble::DiagnosticsInfo info() const;
	std::size_t journal(std::uint8_t *out, std::size_t len) const;

 private:
	mutable k_spinlock lock_{};
	Journal snap_;
	std::uint8_t reset_reason_ = ble::kResetReasonUnavailable;
	std::uint32_t overflows_ = 0;
	bool published_ = false;
	std::size_t seen_size_ = 0;
	std::uint32_t seen_dropped_ = 0;
};

// The process-wide instance behind the provider callbacks.
DiagSnapshot &diag_snapshot();
// Installs the providers into the BLE adapter (any thread, once).
void diag_snapshot_install(std::uint8_t reset_reason);
// AppThread post-handle hook: publishes the core's journal and the command-overflow count.
void diag_snapshot_publish(const AppCore &core, std::uint32_t command_overflows);

} // namespace xbike::app
