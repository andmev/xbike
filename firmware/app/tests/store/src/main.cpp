// L2: the store adapter and the diagnostics snapshot on native_sim (FW2.7). The tests are in
// test_store.cpp and test_diag.cpp; this file holds what the adapter expects from the application.
#include <zephyr/logging/log.h>

#include "adapters/ble/diagnostics.h"
#include "main_fakes.h"

// The adapter code declares this module; in the firmware it is registered by app_thread.cpp.
LOG_MODULE_REGISTER(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace fakes {
xbike::app::ble::DiagnosticsProvider g_info = nullptr;
xbike::app::ble::JournalProvider g_journal = nullptr;
} // namespace fakes

// Stand-ins for the BLE adapter's installers (ble_cycling_zephyr.cpp is not part of this test): they
// keep the pointers so that a test can call what diag_snapshot_install() wired.
namespace xbike::app::ble {
void set_diagnostics_provider(DiagnosticsProvider provider)
{
	fakes::g_info = provider;
}
void set_journal_provider(JournalProvider provider)
{
	fakes::g_journal = provider;
}
} // namespace xbike::app::ble
