// Null stub of the `watchdog` adapter: no hardware watchdog, every boot looks like power-on, until
// FW2.8 replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "watchdog.h"

namespace xbike::app {

namespace {

class NullWatchdog final : public Watchdog {
 public:
	ResetInfo reset_info() override { return ResetInfo{ResetReason::PowerOn, 0}; }
	int start() override { return 0; }
	void feed() override {}
};

} // namespace

Watchdog &watchdog_adapter()
{
	static NullWatchdog adapter;
	return adapter;
}

} // namespace xbike::app
